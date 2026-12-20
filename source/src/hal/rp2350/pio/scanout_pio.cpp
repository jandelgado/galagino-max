// PIO DVI scanout (dvi/scanout.h) for boards whose HDMI socket is not on the
// HSTX pins (Waveshare RP2350-PiZero: GPIO 32..39). The IRQ encodes every
// line with the core's SIO TMDS encoder into lane words; DMA feeds them to
// three PIO serialisers, one bit per system clock (252 MHz).
//
//   LaneLine --DMA ping/pong per lane--> PIO0 SM0..2 tmds_data  --> D0..D2
//   (one word = 2 symbols)               SM3 tmds_clock         --> CK
//
// Each lane has two chained DMA channels, one line per transfer. When
// lane 0's channel finishes, its IRQ requeues the finished channel of every
// lane to the line two ahead: a whole line (8000 cycles) of slack. Rows of
// the 1.5x picture repeat (no blend): the test image measured 5.2 ms of IRQ
// time a frame at 256 wide, blending 7.8 ms.
#ifdef HAL_RP2350
#include "../../../config.h"  // the board profile selects the backend
#ifdef HAL_VIDEO_DVI_PIO
#include "../dvi/dvi_video.h"
#include "../dvi/scanout.h"
#include <hardware/dma.h>
#include <hardware/gpio.h>
#include <hardware/irq.h>
#include <hardware/pio.h>
#include <hardware/sync.h>
#include <hardware/timer.h>
#include <hardware/structs/bus_ctrl.h>
#include <hardware/structs/sio.h>
#include "../../hal_attr.h"
#include "../dvi/timing.h"
#include "lane_line.h"
#include "tmds_serialiser.pio.h"
#ifdef HAL_AUDIO_DVI
#include "../dvi/audio_dvi.h"
#include "../dvi/island_schedule.h"
#endif

namespace hal {

namespace {

using dvi::V_BLANK;
using dvi::V_TOTAL;
using pio::LANES;
using pio::LaneLine;
using pio::LaneIsland;
using tmds::LANE_WORDS;

const PIO dvi_pio = pio0;
const uint32_t PIO_GPIO_BASE = 16;  // pins 32..39 need the upper PIO window
const uint32_t SYMBOLS_PER_WORD = 20;
const uint32_t CLOCK_SM = LANES;
const uint32_t ALL_SMS = 0xfu;
const uint32_t lane_pin[LANES] = {DVI_PIO_D0_PIN, DVI_PIO_D1_PIN, DVI_PIO_D2_PIN};

// SIO TMDS encoder for native RGB565, a pixel pair per write (first pixel
// in the low half): red 15:11, green 10:5, blue 4:0 to the encoder MSBs,
// each pixel doubled. Per core: only the IRQ (emulation core) uses it.
const uint32_t SIO_RGB565_2X = 4u << SIO_TMDS_CTRL_L2_NBITS_LSB | 8u << SIO_TMDS_CTRL_L2_ROT_LSB |
                               5u << SIO_TMDS_CTRL_L1_NBITS_LSB | 3u << SIO_TMDS_CTRL_L1_ROT_LSB |
                               4u << SIO_TMDS_CTRL_L0_NBITS_LSB | 13u << SIO_TMDS_CTRL_L0_ROT_LSB |
                               5u << SIO_TMDS_CTRL_PIX_SHIFT_LSB | SIO_TMDS_CTRL_PIX2_NOSHIFT_BITS;

struct SioEncoder {
  __attribute__((always_inline)) void start() {
    sio_hw->tmds_ctrl = SIO_RGB565_2X | SIO_TMDS_CTRL_CLEAR_BALANCE_BITS;
  }
  __attribute__((always_inline)) void put(uint32_t pair, uint32_t *&l0, uint32_t *&l1, uint32_t *&l2) {
    sio_hw->tmds_wdata = pair;
    *l0++ = sio_hw->tmds_peek_double_l0;
    *l1++ = sio_hw->tmds_peek_double_l1;
    *l2++ = sio_hw->tmds_pop_double_l2;
    *l0++ = sio_hw->tmds_peek_double_l0;
    *l1++ = sio_hw->tmds_peek_double_l1;
    *l2++ = sio_hw->tmds_pop_double_l2;
  }
};

// Lane words of the lines on air. Every line carries its own data island,
// so no buffer serves two queued lines: blank lines per vsync level and DMA
// channel, black and picture lines per channel. A channel's buffers are
// free once its IRQ fires: the other channel is sending its own.
LaneLine blank_buf[2][2];  // [vsync pulse][channel]
LaneLine black_buf[2];     // [channel]
LaneLine line_buf[2];      // [channel]
uint16_t built_width[2];   // picture words line_buf holds

#ifdef HAL_AUDIO_DVI
using hdmi::Held;
using hdmi::Island;
LaneIsland null_island[2];  // [vsync pulse]
LaneIsland acr_island[2];
LaneIsland avi_island;
LaneIsland audio_info_island;
Held held_blank[2][2];
Held held_black[2];
Held held_line[2];
hdmi::IslandSchedule schedule;
#endif

uint32_t data_at;
uint32_t clock_at;
int ch[2][LANES];  // [ping or pong][lane]
uint32_t dma_pong;
uint32_t v_scanline = 2;  // ping and pong are queued before the first IRQ

// stop() runs on the video core: it masks the IRQ and waits until a handler
// running on the other core is done (both flags set before read).
volatile bool irq_busy;
volatile bool resyncing;

uint32_t lane0Channels() {
  return (1u << ch[0][0]) | (1u << ch[1][0]);
}

#ifdef HAL_AUDIO_DVI
// Data island of `scanline` as island_schedule.h picks it.
HAL_FAST_CODE void writeIsland(LaneLine &out, Held &held, uint32_t scanline) {
  const bool vpulse = dvi::inVsyncPulse(scanline);
  switch (hdmi::pickIsland(schedule, scanline, held)) {
  case Island::KEEP:
    return;
  case Island::NULL_PACKET:
    pio::putIsland(out, null_island[vpulse]);
    return;
  case Island::ACR:
    pio::putIsland(out, acr_island[vpulse]);
    return;
  case Island::AVI:
    pio::putIsland(out, avi_island);
    return;
  case Island::AUDIO_INFO:
    pio::putIsland(out, audio_info_island);
    return;
  case Island::SAMPLES:
    break;
  }

  hdmi::Packet p;
  hdmi::nextSamples(schedule, p, hdmi::audioRing);
  pio::putPacket(out, p, vpulse ? hdmi::VSync::PULSE : hdmi::VSync::OFF);
}
#endif

// The lane words of `line` (0 .. V_TOTAL - 1) for DMA channel `c`.
HAL_FAST_CODE const LaneLine *buildLine(uint32_t line, uint32_t c) {
  if (line < V_BLANK) {
    const uint32_t vp = dvi::inVsyncPulse(line) ? 1u : 0u;
#ifdef HAL_AUDIO_DVI
    writeIsland(blank_buf[vp][c], held_blank[vp][c], line);
#endif
    return &blank_buf[vp][c];
  }

  const uint32_t active = line - V_BLANK;
  const DviVideo::Line l = DviVideo::line(active);
  if (l.kind == DviVideo::Line::Kind::BORDER) {
#ifdef HAL_AUDIO_DVI
    writeIsland(black_buf[c], held_black[c], line);
#endif
    return &black_buf[c];
  }

  // native mode is HSTX only: a native line stays black
  const bool picture = l.kind == DviVideo::Line::Kind::PICTURE;
  const uint16_t width = picture ? l.width : 0;
  pio::clearBorder(line_buf[c], built_width[c], width);
  built_width[c] = width;
  if (picture) {
    SioEncoder enc;
    pio::encodeRow(line_buf[c], l.a, width, l.flip, enc);
  }
#ifdef HAL_AUDIO_DVI
  writeIsland(line_buf[c], held_line[c], line);
#endif
  DviVideo::lineDone(l, active);
  return &line_buf[c];
}

HAL_FAST_CODE void scanoutLine() {
  const uint32_t done = pio::finishedBuffer(dma_hw->ints0, 1u << ch[0][0], 1u << ch[1][0], dma_pong);
  if (done == pio::NO_BUFFER) {
    return;
  }
  dma_hw->ints0 = 1u << ch[done][0];
  dma_pong = done ^ 1u;
#ifdef HAL_AUDIO_DVI
  hdmi::scheduleLine(schedule);
#endif

  // lanes 1 and 2 trail lane 0 by a few cycles: buildLine() rewrites the
  // buffer from its start while they still send its last words (safe), a
  // channel is re-armed only once idle
  const LaneLine *src = buildLine(v_scanline, done);
  for (uint32_t lane = 0; lane < LANES; lane++) {
    dma_channel_hw_t *c = &dma_hw->ch[ch[done][lane]];
    while (c->ctrl_trig & DMA_CH0_CTRL_TRIG_BUSY_BITS) {
    }
    c->read_addr = (uintptr_t)(*src)[lane];
    c->transfer_count = LANE_WORDS;
  }

  v_scanline++;
  if (v_scanline == V_TOTAL) {
    v_scanline = 0;
    DviVideo::frameDone();
  }
}

HAL_FAST_CODE void irq() {
  irq_busy = true;
  __dmb();
  if (resyncing) {
    dma_hw->ints0 = lane0Channels();
  } else {
    scanoutLine();
  }
  __dmb();
  irq_busy = false;
}

void initLines() {
#ifdef HAL_AUDIO_DVI
  using hdmi::VSync;
  hdmi::Packet p;
  hdmi::nullPacket(p);
  pio::laneIsland(null_island[0], p, VSync::OFF);
  pio::laneIsland(null_island[1], p, VSync::PULSE);
  hdmi::acrPacket(p, hdmi::ACR_N, hdmi::ACR_CTS);
  pio::laneIsland(acr_island[0], p, VSync::OFF);
  pio::laneIsland(acr_island[1], p, VSync::PULSE);
  hdmi::aviInfoFrame(p);
  pio::laneIsland(avi_island, p, VSync::OFF);
  hdmi::audioInfoFrame(p);
  pio::laneIsland(audio_info_island, p, VSync::OFF);
  const LaneIsland *null_off = &null_island[0];
  const LaneIsland *null_pulse = &null_island[1];
#else
  const LaneIsland *null_off = nullptr;
  const LaneIsland *null_pulse = nullptr;
#endif

  for (uint32_t c = 0; c < 2; c++) {
    pio::lineWords(blank_buf[0][c], hdmi::Line::BLANK, hdmi::VSync::OFF, null_off);
    pio::lineWords(blank_buf[1][c], hdmi::Line::BLANK, hdmi::VSync::PULSE, null_pulse);
    pio::lineWords(black_buf[c], hdmi::Line::ACTIVE, hdmi::VSync::OFF, null_off);
    pio::lineWords(line_buf[c], hdmi::Line::ACTIVE, hdmi::VSync::OFF, null_off);
    built_width[c] = 0;
#ifdef HAL_AUDIO_DVI
    held_blank[0][c] = Held::NULL_OFF;
    held_blank[1][c] = Held::NULL_PULSE;
    held_black[c] = Held::NULL_OFF;
    held_line[c] = Held::NULL_OFF;
#endif
  }
}

void padSetup(uint32_t pin) {
  // as libdvi: weak, slow edges against ringing through the 200R
  for (uint32_t p = pin; p < pin + 2; p++) {
    pio_gpio_init(dvi_pio, p);
    gpio_set_drive_strength(p, GPIO_DRIVE_STRENGTH_2MA);
    gpio_set_slew_rate(p, GPIO_SLEW_RATE_SLOW);
    gpio_set_input_enabled(p, false);
  }
}

void pioSetup() {
  pio_set_gpio_base(dvi_pio, PIO_GPIO_BASE);
  data_at = pio_add_program(dvi_pio, &tmds_data_program);
  clock_at = pio_add_program(dvi_pio, &tmds_clock_program);

  for (uint32_t lane = 0; lane < LANES; lane++) {
    const uint32_t pin = lane_pin[lane];
    pio_sm_config c = tmds_data_program_get_default_config(data_at);
    sm_config_set_sideset_pin_base(&c, pin);
    sm_config_set_out_shift(&c, true, true, SYMBOLS_PER_WORD);
    sm_config_set_fifo_join(&c, PIO_FIFO_JOIN_TX);
    sm_config_set_clkdiv_int_frac(&c, 1, 0);
    padSetup(pin);
    pio_sm_set_consecutive_pindirs(dvi_pio, lane, pin, 2, true);
    pio_sm_init(dvi_pio, lane, data_at, &c);
  }

  pio_sm_config c = tmds_clock_program_get_default_config(clock_at);
  sm_config_set_sideset_pin_base(&c, DVI_PIO_CK_PIN);
  sm_config_set_clkdiv_int_frac(&c, 1, 0);
  padSetup(DVI_PIO_CK_PIN);
  pio_sm_set_consecutive_pindirs(dvi_pio, CLOCK_SM, DVI_PIO_CK_PIN, 2, true);
  pio_sm_init(dvi_pio, CLOCK_SM, clock_at, &c);
}

// ping and pong of every lane carry blank lines 0 and 1, as at start
void queueBlankLines() {
  for (uint32_t lane = 0; lane < LANES; lane++) {
    for (uint32_t b = 0; b < 2; b++) {
      dma_channel_set_read_addr(ch[b][lane], blank_buf[0][b][lane], false);
      dma_channel_set_trans_count(ch[b][lane], LANE_WORDS, false);
    }
  }
  dma_pong = 0;
  v_scanline = 2;
}

void dmaSetup() {
  for (uint32_t lane = 0; lane < LANES; lane++) {
    ch[0][lane] = dma_claim_unused_channel(true);
    ch[1][lane] = dma_claim_unused_channel(true);
  }
  for (uint32_t lane = 0; lane < LANES; lane++) {
    for (uint32_t b = 0; b < 2; b++) {
      dma_channel_config c = dma_channel_get_default_config(ch[b][lane]);
      channel_config_set_chain_to(&c, ch[b ^ 1u][lane]);
      channel_config_set_dreq(&c, pio_get_dreq(dvi_pio, lane, true));
      dma_channel_configure(ch[b][lane], &c, &dvi_pio->txf[lane], blank_buf[0][b][lane], LANE_WORDS, false);
    }
  }
}

uint32_t allChannels() {
  uint32_t mask = 0;
  for (uint32_t lane = 0; lane < LANES; lane++) {
    mask |= (1u << ch[0][lane]) | (1u << ch[1][lane]);
  }
  return mask;
}

} // namespace

namespace scanout {

void begin() {
  initLines();
  pioSetup();
  dmaSetup();
  dma_hw->ints0 = lane0Channels();
  dma_hw->inte0 = lane0Channels();
  bus_ctrl_hw->priority = BUSCTRL_BUS_PRIORITY_DMA_W_BITS | BUSCTRL_BUS_PRIORITY_DMA_R_BITS;
}

void enableIrq() {
  irq_set_exclusive_handler(DMA_IRQ_0, irq);
  irq_set_priority(DMA_IRQ_0, PICO_HIGHEST_IRQ_PRIORITY);
  irq_set_enabled(DMA_IRQ_0, true);
}

// fill the FIFOs first, then start all four serialisers on the same clock
void start() {
  static const uint32_t FILL_TIMEOUT_US = 100000;
  dma_start_channel_mask((1u << ch[0][0]) | (1u << ch[0][1]) | (1u << ch[0][2]));
  const uint32_t t0 = time_us_32();
  for (uint32_t lane = 0; lane < LANES; lane++) {
    while (!pio_sm_is_tx_fifo_full(dvi_pio, lane)) {
      if (time_us_32() - t0 > FILL_TIMEOUT_US) {
        panic("PIO DVI: lane %u FIFO not filled", (unsigned)lane);  // DMA not running
      }
    }
  }
  pio_enable_sm_mask_in_sync(dvi_pio, ALL_SMS);
}

void stop() {
  resyncing = true;
  __dmb();
  hw_clear_bits(&dma_hw->inte0, lane0Channels());
  while (irq_busy) {
  }

  // serialisers first: a lane must not run on while another one restarts
  pio_set_sm_mask_enabled(dvi_pio, ALL_SMS, false);

  // RP2350-E5: clear EN on every channel before the abort, else a chained
  // partner can re-trigger an aborted channel with stale config
  const uint32_t mask = allChannels();
  for (uint32_t b = 0; b < 2; b++) {
    for (uint32_t lane = 0; lane < LANES; lane++) {
      hw_clear_bits(&dma_hw->ch[ch[b][lane]].al1_ctrl, DMA_CH0_CTRL_TRIG_EN_BITS);
    }
  }
  dma_hw->abort = mask;
  while (dma_hw->abort & mask) {
  }
  dma_hw->ints0 = lane0Channels();
  for (uint32_t b = 0; b < 2; b++) {
    for (uint32_t lane = 0; lane < LANES; lane++) {
      hw_set_bits(&dma_hw->ch[ch[b][lane]].al1_ctrl, DMA_CH0_CTRL_TRIG_EN_BITS);
    }
  }

  // every state machine back to its program start with empty FIFOs; a
  // restart keeps the OSR: empty it, else a lane first shifts out the rest
  // of the old word and its symbols slip against the clock lane. The pull
  // (FIFO empty: loads X) resets the shift count so the out never stalls.
  for (uint32_t sm = 0; sm <= CLOCK_SM; sm++) {
    pio_sm_clear_fifos(dvi_pio, sm);
    pio_sm_restart(dvi_pio, sm);
    if (sm != CLOCK_SM) {
      pio_sm_exec(dvi_pio, sm, pio_encode_pull(false, false));
      pio_sm_exec(dvi_pio, sm, pio_encode_out(pio_null, 32));
    }
    pio_sm_exec(dvi_pio, sm, pio_encode_jmp(sm == CLOCK_SM ? clock_at : data_at));
  }
  pio_clkdiv_restart_sm_mask(dvi_pio, ALL_SMS);

  queueBlankLines();
  built_width[0] = built_width[1] = pio::PIXEL_WORDS;
}

void restart() {
  hw_set_bits(&dma_hw->inte0, lane0Channels());
  __dmb();
  resyncing = false;
  start();
}

#ifdef HAL_AUDIO_DVI
uint32_t underruns() {
  return schedule.underruns;
}
#endif

} // namespace scanout

} // namespace hal

#endif // HAL_VIDEO_DVI_PIO
#endif // HAL_RP2350
