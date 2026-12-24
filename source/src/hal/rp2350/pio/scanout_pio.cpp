// PIO DVI scanout (dvi/scanout.h) for boards whose HDMI socket is not on the
// HSTX pins (Waveshare RP2350-PiZero: GPIO 32..39). The IRQ encodes every
// line with the core's SIO TMDS encoder into lane words; DMA feeds them to
// three PIO serialisers, one bit per system clock (252 MHz).
//
//   header + body --DMA per lane--> PIO0 SM0..2 tmds_data  --> D0..D2
//   (one word = 2 symbols)          SM3 tmds_clock         --> CK
//
// Each lane has four chained DMA channels, two per line (lane_line.h):
//
//   hdr ping -> body ping -> hdr pong -> body pong -> hdr ping ...
//
// The header (80 words) comes from a buffer per line kind, the body (320)
// from the encoded picture or one repeated word (blank, black lines): 13 KB
// instead of 38 KB of whole lines. When lane 0's body finishes, its IRQ
// requeues the finished pair of every lane to the line two ahead: a whole
// line (8000 cycles) of slack. Rows of the 1.5x picture repeat, encoded once
// (PictureBuffers), or blend for machines with useRowBlend().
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
using pio::LaneBody;
using pio::LaneHeader;
using pio::LaneIsland;
using pio::PIXEL_WORDS;
using pio::PREFIX_WORDS;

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
  // Assembly: low registers and store pairs, 30 instead of 70 code bytes.
  // Code and data share the core's bus to the RAM, so size is time here.
  __attribute__((always_inline)) void put(uint32_t pair, uint32_t *&l0, uint32_t *&l1, uint32_t *&l2) {
    register uint32_t r0 __asm__("r0") = pair;
    __asm__ volatile(
        "str   r0, [%[tmds]]\n"
        "ldr   r0, [%[tmds], %[peek0]]\n"
        "ldr   r2, [%[tmds], %[peek1]]\n"
        "ldr   r4, [%[tmds], %[pop2]]\n"  // on to the second pixel, all lanes
        "ldr   r1, [%[tmds], %[peek0]]\n"
        "ldr   r3, [%[tmds], %[peek1]]\n"
        "ldr   r5, [%[tmds], %[pop2]]\n"
        "stmia %[l0]!, {r0, r1}\n"
        "stmia %[l1]!, {r2, r3}\n"
        "stmia %[l2]!, {r4, r5}\n"
        : "+r"(r0), [l0] "+r"(l0), [l1] "+r"(l1), [l2] "+r"(l2)
        : [tmds] "l"(&sio_hw->tmds_wdata),
          [peek0] "I"(SIO_TMDS_PEEK_DOUBLE_L0_OFFSET - SIO_TMDS_WDATA_OFFSET),
          [peek1] "I"(SIO_TMDS_PEEK_DOUBLE_L1_OFFSET - SIO_TMDS_WDATA_OFFSET),
          [pop2] "I"(SIO_TMDS_POP_DOUBLE_L2_OFFSET - SIO_TMDS_WDATA_OFFSET)
        : "r1", "r2", "r3", "r4", "r5", "memory");
  }
};

// Lane words of the lines on air. Every line carries its own data island,
// so no header serves two queued lines: blank headers per vsync level and
// channel pair, active headers (black and picture lines) per pair. A pair's
// headers are free once its IRQ fires: the other pair is sending its own.
// The repeated body words are read by DMA, so they live in RAM.
LaneHeader blank_hdr[2][2];        // [vsync pulse][pair]
LaneHeader active_hdr[2];          // [pair]
LaneBody line_buf[2];              // picture lines, shared by both pairs
pio::PictureBuffers pictures;      // the line_buf each line sends
uint32_t blank_word[2][LANES];     // [vsync pulse]: blank line body
uint32_t black_word[LANES];        // border and black line body
uint16_t built_width[2];           // picture words line_buf holds

#ifdef HAL_AUDIO_DVI
using hdmi::Held;
using hdmi::Island;
LaneIsland null_island[2];  // [vsync pulse]
LaneIsland acr_island[2];
LaneIsland avi_island;
LaneIsland audio_info_island;
Held held_blank[2][2];
Held held_active[2];
hdmi::IslandSchedule schedule;
#endif

uint32_t data_at;
uint32_t clock_at;
int hdr_ch[2][LANES];          // [ping or pong][lane]
int body_ch[2][LANES];
uint32_t body_ctrl[2][LANES];  // CTRL of the body channel, read increment off
uint32_t dma_pong;
uint32_t v_scanline = 2;  // ping and pong are queued before the first IRQ

// stop() runs on the video core: it masks the IRQ and waits until a handler
// running on the other core is done (both flags set before read).
volatile bool irq_busy;
volatile bool resyncing;

uint32_t lane0Channels() {
  return (1u << body_ch[0][0]) | (1u << body_ch[1][0]);
}

// What one queued line sends: the header, then the picture (incrementing
// read) or one word per lane repeated over the body.
struct LineSource {
  const LaneHeader *header;
  const LaneBody *picture;  // nullptr: fill
  const uint32_t *fill;     // [LANES]
};

#ifdef HAL_AUDIO_DVI
// Data island of `scanline` as island_schedule.h picks it.
HAL_FAST_CODE void writeIsland(LaneHeader &out, Held &held, uint32_t scanline) {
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

// The picture row(s) of `l` into `out`. Not inlined: the IRQ handler's own
// variables would push the row pointers out of the registers (15 % slower).
__attribute__((noinline)) HAL_FAST_CODE void encodePicture(LaneBody &out, const DviVideo::Line &l) {
  SioEncoder enc;
  pio::encodeRow(out, l.a, l.q ? l.b : nullptr, l.width, l.flip, enc);
}

// The sources of `line` (0 .. V_TOTAL - 1) for DMA channel pair `c`.
HAL_FAST_CODE LineSource buildLine(uint32_t line, uint32_t c) {
  if (line < V_BLANK) {
    const uint32_t vp = dvi::inVsyncPulse(line) ? 1u : 0u;
#ifdef HAL_AUDIO_DVI
    writeIsland(blank_hdr[vp][c], held_blank[vp][c], line);
#endif
    return {&blank_hdr[vp][c], nullptr, blank_word[vp]};
  }

#ifdef HAL_AUDIO_DVI
  writeIsland(active_hdr[c], held_active[c], line);
#endif
  const uint32_t active = line - V_BLANK;
  const DviVideo::Line l = DviVideo::line(active);
  if (l.kind == DviVideo::Line::Kind::BORDER) {
    return {&active_hdr[c], nullptr, black_word};
  }

  // native mode is HSTX only: a native line stays black
  if (l.kind != DviVideo::Line::Kind::PICTURE) {
    DviVideo::lineDone(l, active);
    return {&active_hdr[c], nullptr, black_word};
  }

  const bool encode = pictures.next(active, l.a, l.q, l.width, l.flip);
  const uint32_t b = pictures.index();
  if (encode) {
    pio::clearBorder(line_buf[b], built_width[b], l.width);
    built_width[b] = l.width;
    encodePicture(line_buf[b], l);
  }
  DviVideo::lineDone(l, active);
  return {&active_hdr[c], &line_buf[b], nullptr};
}

// Re-arm pair `c` of `lane` (idle) without triggering it: the chain does.
HAL_FAST_CODE void queueLine(uint32_t c, uint32_t lane, const LineSource &src) {
  dma_channel_hw_t *hdr = &dma_hw->ch[hdr_ch[c][lane]];
  dma_channel_hw_t *body = &dma_hw->ch[body_ch[c][lane]];
  while (body->ctrl_trig & DMA_CH0_CTRL_TRIG_BUSY_BITS) {
  }
  hdr->read_addr = (uintptr_t)(*src.header)[lane];
  hdr->transfer_count = PREFIX_WORDS;
  if (src.picture) {
    body->al1_ctrl = body_ctrl[c][lane] | DMA_CH0_CTRL_TRIG_INCR_READ_BITS;
    body->read_addr = (uintptr_t)(*src.picture)[lane];
  } else {
    body->al1_ctrl = body_ctrl[c][lane];
    body->read_addr = (uintptr_t)&src.fill[lane];
  }
  body->transfer_count = PIXEL_WORDS;
}

HAL_FAST_CODE void scanoutLine() {
  const uint32_t done =
      pio::finishedBuffer(dma_hw->ints0, 1u << body_ch[0][0], 1u << body_ch[1][0], dma_pong);
  if (done == pio::NO_BUFFER) {
    return;
  }
  dma_hw->ints0 = 1u << body_ch[done][0];
  dma_pong = done ^ 1u;
#ifdef HAL_AUDIO_DVI
  hdmi::scheduleLine(schedule);
#endif

  // lanes 1 and 2 trail lane 0 by a few cycles: buildLine() rewrites the
  // buffers from their start while they still send their last words (safe),
  // a pair is re-armed only once idle
  const LineSource src = buildLine(v_scanline, done);
  for (uint32_t lane = 0; lane < LANES; lane++) {
    queueLine(done, lane, src);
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

  for (uint32_t lane = 0; lane < LANES; lane++) {
    blank_word[0][lane] = pio::blankBody(lane, hdmi::VSync::OFF);
    blank_word[1][lane] = pio::blankBody(lane, hdmi::VSync::PULSE);
    black_word[lane] = pio::BLACK_PAIR;
  }

  for (uint32_t c = 0; c < 2; c++) {
    pio::headerWords(blank_hdr[0][c], hdmi::Line::BLANK, hdmi::VSync::OFF, null_off);
    pio::headerWords(blank_hdr[1][c], hdmi::Line::BLANK, hdmi::VSync::PULSE, null_pulse);
    pio::headerWords(active_hdr[c], hdmi::Line::ACTIVE, hdmi::VSync::OFF, null_off);
    pio::clearBorder(line_buf[c], PIXEL_WORDS, 0);
    built_width[c] = 0;
#ifdef HAL_AUDIO_DVI
    held_blank[0][c] = Held::NULL_OFF;
    held_blank[1][c] = Held::NULL_PULSE;
    held_active[c] = Held::NULL_OFF;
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
  for (uint32_t b = 0; b < 2; b++) {
    for (uint32_t lane = 0; lane < LANES; lane++) {
      queueLine(b, lane, {&blank_hdr[0][b], nullptr, blank_word[0]});
    }
  }
  dma_pong = 0;
  v_scanline = 2;
}

// one channel to the lane's TX FIFO, chained to `next`
dma_channel_config laneChannel(int channel, int next, uint32_t lane) {
  dma_channel_config c = dma_channel_get_default_config(channel);
  channel_config_set_chain_to(&c, next);
  channel_config_set_dreq(&c, pio_get_dreq(dvi_pio, lane, true));
  return c;
}

void dmaSetup() {
  for (uint32_t lane = 0; lane < LANES; lane++) {
    for (uint32_t b = 0; b < 2; b++) {
      hdr_ch[b][lane] = dma_claim_unused_channel(true);
      body_ch[b][lane] = dma_claim_unused_channel(true);
    }
  }

  for (uint32_t lane = 0; lane < LANES; lane++) {
    for (uint32_t b = 0; b < 2; b++) {
      dma_channel_config hdr = laneChannel(hdr_ch[b][lane], body_ch[b][lane], lane);
      dma_channel_configure(hdr_ch[b][lane], &hdr, &dvi_pio->txf[lane], blank_hdr[0][b][lane], PREFIX_WORDS,
                            false);

      dma_channel_config body = laneChannel(body_ch[b][lane], hdr_ch[b ^ 1u][lane], lane);
      channel_config_set_read_increment(&body, false);
      body_ctrl[b][lane] = channel_config_get_ctrl_value(&body);
      dma_channel_configure(body_ch[b][lane], &body, &dvi_pio->txf[lane], &blank_word[0][lane], PIXEL_WORDS,
                            false);
    }
  }
}

uint32_t allChannels() {
  uint32_t mask = 0;
  for (uint32_t lane = 0; lane < LANES; lane++) {
    for (uint32_t b = 0; b < 2; b++) {
      mask |= (1u << hdr_ch[b][lane]) | (1u << body_ch[b][lane]);
    }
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
  dma_start_channel_mask((1u << hdr_ch[0][0]) | (1u << hdr_ch[0][1]) | (1u << hdr_ch[0][2]));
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
  for (uint32_t i = 0; i < NUM_DMA_CHANNELS; i++) {
    if (mask & (1u << i)) {
      hw_clear_bits(&dma_hw->ch[i].al1_ctrl, DMA_CH0_CTRL_TRIG_EN_BITS);
    }
  }
  dma_hw->abort = mask;
  while (dma_hw->abort & mask) {
  }
  dma_hw->ints0 = lane0Channels();
  for (uint32_t i = 0; i < NUM_DMA_CHANNELS; i++) {
    if (mask & (1u << i)) {
      hw_set_bits(&dma_hw->ch[i].al1_ctrl, DMA_CH0_CTRL_TRIG_EN_BITS);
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
