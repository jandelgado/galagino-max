// PIO DVI test image for boards whose HDMI socket is not on the HSTX pins
// (Waveshare RP2350-PiZero: GPIO 32..39), 640x480 60 Hz. Bare metal (no
// FreeRTOS, no galagino). The scanout IRQ encodes a galagino-like
// framebuffer (288 rows, SPI byte order) with the SIO TMDS encoder and
// measures what that costs; keys on USB serial switch the line mode and
// the row width (see Mode, readKeys). Prints frame rate and IRQ cost once
// per second.
//
//   lane line tables --DMA ping/pong--> PIO0 SM0..2 tmds_data --> D0..D2
//   (one word = 2 symbols)                 SM3 tmds_clock    --> CK
//
// Each lane has two chained DMA channels, one scan line per transfer. When
// lane 0's channel finishes, its IRQ requeues the finished channel of every
// lane to the line two ahead: a whole line (8000 cycles) of slack.
#include <math.h>
#include <stdio.h>
#include "pico/stdlib.h"
#include "hardware/clocks.h"
#include "hardware/dma.h"
#include "hardware/gpio.h"
#include "hardware/irq.h"
#include "hardware/pio.h"
#include "hardware/sync.h"
#include "hardware/vreg.h"
#include "hardware/structs/bus_ctrl.h"
#include "hardware/structs/m33.h"
#include "hardware/structs/sio.h"
#include "hal/rp2350/dvi/dvi_line.h"
#include "hal/rp2350/hstx/hdmi_line.h"
#include "hal/rp2350/pio/tmds_lane.h"
#include "tmds_serialiser.pio.h"
#include BOARD_PROFILE

namespace {

using hal::tmds::LANE_WORDS;
using hal::tmds::LINE_CLOCKS;

const uint32_t LANES = 3;
const uint32_t V_FRONT_PORCH = 10;
const uint32_t V_SYNC_WIDTH = 2;
const uint32_t V_BACK_PORCH = 33;
const uint32_t V_ACTIVE = 480;
const uint32_t V_BLANK = V_FRONT_PORCH + V_SYNC_WIDTH + V_BACK_PORCH;
const uint32_t V_TOTAL = V_BLANK + V_ACTIVE;
const uint32_t H_BLANK = hal::hstx::H_FRONT_PORCH + hal::hstx::H_SYNC_WIDTH + hal::hstx::H_BACK_PORCH;
const uint32_t PIO_GPIO_BASE = 16;  // pins 32..39 need the upper PIO window
const uint32_t SYMBOLS_PER_WORD = 20;
const uint32_t CLOCK_SM = LANES;

typedef uint32_t LaneLine[LANES][LANE_WORDS];

// Source picture as galagino renders it: RGB565 in SPI byte order, 288 rows
// of up to 256 pixels, shown 2x wide on 432 lines (rows blended 1.5x).
const uint32_t SRC_ROWS = 288;
const uint32_t SRC_WIDTH = 256;
const uint32_t PIC_LINES = hal::dvi::scaledLines(SRC_ROWS);
const uint32_t PIC_TOP = (V_ACTIVE - PIC_LINES) / 2;
const uint32_t PREFIX_WORDS = H_BLANK / 2;           // lane words before the pixels
const uint32_t PIXEL_WORDS = hal::hstx::H_ACTIVE / 2;  // lane words of 640 pixels
const uint32_t WIDE_ROWS = 8;                         // 1x source: a ring of 640 px rows

// Black border: the pair the SIO encoder itself sends for black from a
// cleared balance (both symbols decode to 0).
const uint32_t BLACK_PAIR = hal::tmds::lanePair(0x100, 0x3ff);

// SIO TMDS encoder for native RGB565, a pixel pair per write (first pixel
// in the low half): red 15:11, green 10:5, blue 4:0 to the encoder MSBs.
const uint32_t SIO_RGB565 = 4u << SIO_TMDS_CTRL_L2_NBITS_LSB | 8u << SIO_TMDS_CTRL_L2_ROT_LSB |
                            5u << SIO_TMDS_CTRL_L1_NBITS_LSB | 3u << SIO_TMDS_CTRL_L1_ROT_LSB |
                            4u << SIO_TMDS_CTRL_L0_NBITS_LSB | 13u << SIO_TMDS_CTRL_L0_ROT_LSB |
                            5u << SIO_TMDS_CTRL_PIX_SHIFT_LSB;  // 16 bits per pixel

// BASELINE: today's HSTX IRQ work (line2x into a scratch row), no encoding,
// black picture. BLEND: 432 lines encoded, mixed rows blended. REPEAT: a
// mixed line repeats the line above (288 encodes). ONE_X: 640 px, 480 lines.
enum class Mode : uint8_t { BASELINE, BLEND, REPEAT, ONE_X };

uint16_t fb[SRC_ROWS][SRC_WIDTH];
uint16_t wide[WIDE_ROWS][hal::hstx::H_ACTIVE];
uint32_t scratch[2 * SRC_WIDTH];

// Lane words of the lines on air. Every line carries its own data island,
// so no buffer serves two queued lines: blank lines per vsync level and
// DMA channel, black lines per channel, two lines built from the picture.
LaneLine blank_buf[2][2];  // [vsync pulse][channel]
LaneLine black_buf[2];     // [channel]
LaneLine line_buf[2];

// What a buffer's island slot holds: a null island is copied only when the
// slot held something else (most lines carry no packet).
enum Held : uint8_t { HELD_OTHER, HELD_NULL_OFF, HELD_NULL_PULSE };
Held held_blank[2][2];
Held held_black[2];
Held held_line[2];

// HDMI audio as hstx/scanout_hstx.cpp: 48 kHz, four samples per packet, a
// packet on every line one is due (200 a frame); vblank lines carry Audio
// Clock Regeneration and the InfoFrames. Test sound: 1 kHz sine, 1/8 scale.
const uint32_t AUDIO_HZ = 48000;
const uint32_t LINE_HZ = 25200000 / LINE_CLOCKS;
const uint32_t PACKET_SAMPLES = 4;
const uint32_t ACR_N = 6144;  // HDMI table for 48 kHz at 25.2 MHz
const uint32_t ACR_CTS = 25200;
const uint32_t AVI_LINE = 1;
const uint32_t AUDIO_INFO_LINE = 2;
const uint32_t ISLAND_CLOCK = hal::hstx::H_FRONT_PORCH + hal::hdmi::W_PREAMBLE;
const uint32_t ISLAND_LANE_WORDS = hal::hdmi::ISLAND_WORDS / 2;
const uint32_t TONE_PERIOD = AUDIO_HZ / 1000;
const int32_t TONE_AMPLITUDE = 32767 / 8;

typedef uint32_t LaneIsland[LANES][ISLAND_LANE_WORDS];
LaneIsland null_island[2];  // [vsync pulse]
LaneIsland acr_island[2];
LaneIsland avi_island;
LaneIsland audio_info_island;
int16_t tone_table[TONE_PERIOD];
uint32_t audio_due;  // samples x line rate
uint32_t cs_frame;   // IEC 60958 channel status frame
uint32_t tone_phase;
volatile bool tone_on;

// A packet line may carry, or only a null packet (REPEAT: the line's buffer
// goes on air twice, a packet would play twice).
enum class Packets : uint8_t { ANY, NULL_ONLY };

const PIO pio = pio0;
const uint32_t lane_pin[LANES] = {DVI_PIO_D0_PIN, DVI_PIO_D1_PIN, DVI_PIO_D2_PIN};
int ch[2][LANES];  // [ping or pong][lane]
uint32_t dma_pong = 0;
uint32_t v_scanline = 2;  // ping and pong are queued before the first IRQ
const LaneLine *last_line = &blank_buf[0][1];
uint32_t built_width[2];
Mode mode = Mode::BLEND;
uint32_t width = 240;
volatile Mode pending_mode = Mode::BLEND;
volatile uint32_t pending_width = 240;
volatile uint32_t frames;

// Per frame in the IRQ, summed for the main loop (read with IRQs off).
// underruns: IRQ exits with no DMA words left on air (requeue too late).
struct Stats {
  uint32_t frames, irqs, cycles, max_cycles, encodes, min_left, underruns;
};
Stats stats;
uint32_t frame_encodes;

void resetStats(void) {
  stats = Stats{0, 0, 0, 0, 0, LANE_WORDS, 0};
}

bool inVsyncPulse(uint32_t line) {
  return line >= V_FRONT_PORCH && line < V_FRONT_PORCH + V_SYNC_WIDTH;
}

// Doubled pixels of row a (blended with b if given) into the lane words,
// centred; the border words around them stay black.
void __not_in_flash_func(encode2x)(const uint16_t *a, const uint16_t *b, LaneLine *out) {
  const uint32_t first = PREFIX_WORDS + (PIXEL_WORDS - width) / 2;
  uint32_t *l0 = (*out)[0] + first;
  uint32_t *l1 = (*out)[1] + first;
  uint32_t *l2 = (*out)[2] + first;
  sio_hw->tmds_ctrl = SIO_RGB565 | SIO_TMDS_CTRL_PIX2_NOSHIFT_BITS | SIO_TMDS_CTRL_CLEAR_BALANCE_BITS;

  for (uint32_t x = 0; x < width; x += 2) {
    uint32_t pair = hal::dvi::pairAt(a, x);
    if (b) {
      pair = hal::dvi::avgPair(pair, hal::dvi::pairAt(b, x));
    }
    sio_hw->tmds_wdata = pair;
    *l0++ = sio_hw->tmds_peek_double_l0;
    *l1++ = sio_hw->tmds_peek_double_l1;
    *l2++ = sio_hw->tmds_pop_double_l2;
    *l0++ = sio_hw->tmds_peek_double_l0;
    *l1++ = sio_hw->tmds_peek_double_l1;
    *l2++ = sio_hw->tmds_pop_double_l2;
  }
}

// 640 pixels at 1x into the lane words.
void __not_in_flash_func(encode1x)(const uint16_t *row, LaneLine *out) {
  uint32_t *l0 = (*out)[0] + PREFIX_WORDS;
  uint32_t *l1 = (*out)[1] + PREFIX_WORDS;
  uint32_t *l2 = (*out)[2] + PREFIX_WORDS;
  sio_hw->tmds_ctrl = SIO_RGB565 | SIO_TMDS_CTRL_CLEAR_BALANCE_BITS;

  for (uint32_t x = 0; x < hal::hstx::H_ACTIVE; x += 2) {
    sio_hw->tmds_wdata = hal::dvi::pairAt(row, x);
    *l0++ = sio_hw->tmds_peek_double_l0;
    *l1++ = sio_hw->tmds_peek_double_l1;
    *l2++ = sio_hw->tmds_pop_double_l2;
  }
}

// Index of a line buffer the DMA does not read: not the one queued last.
// Pixels of a wider picture built there before go black; clearing only
// that rest keeps the IRQ short (a full clear came within 42 words of the
// deadline).
uint32_t __not_in_flash_func(freeBuffer)(uint32_t pixelWords) {
  const uint32_t b = last_line == &line_buf[0] ? 1u : 0u;
  const uint32_t built = built_width[b];
  if (built > pixelWords) {
    const uint32_t from = PREFIX_WORDS + (PIXEL_WORDS - built) / 2;
    const uint32_t keep = PREFIX_WORDS + (PIXEL_WORDS - pixelWords) / 2;
    const uint32_t side = keep - from;
    for (uint32_t lane = 0; lane < LANES; lane++) {
      for (uint32_t i = 0; i < side; i++) {
        line_buf[b][lane][from + i] = BLACK_PAIR;
        line_buf[b][lane][keep + pixelWords + i] = BLACK_PAIR;
      }
    }
  }
  built_width[b] = pixelWords;
  return b;
}

void __not_in_flash_func(putIsland)(LaneLine *out, const LaneIsland &island) {
  for (uint32_t lane = 0; lane < LANES; lane++) {
    for (uint32_t i = 0; i < ISLAND_LANE_WORDS; i++) {
      (*out)[lane][ISLAND_CLOCK / 2 + i] = island[lane][i];
    }
  }
}

void __not_in_flash_func(splitIsland)(const uint32_t *raw, uint32_t *l0, uint32_t *l1, uint32_t *l2) {
  hal::tmds::splitLanes(raw, hal::hdmi::ISLAND_WORDS, l0, l1, l2);
}

// Data island of line `scanline`, the schedule of hstx/scanout_hstx.cpp:
// fixed packets on some vblank lines, else an audio packet when one is
// due, else a null packet.
void __not_in_flash_func(writeIsland)(LaneLine *out, Held &held, uint32_t scanline, Packets packets) {
  const bool vpulse = inVsyncPulse(scanline);
  const hal::hdmi::VSync v = vpulse ? hal::hdmi::VSync::PULSE : hal::hdmi::VSync::OFF;
  const bool backPorch = scanline >= V_FRONT_PORCH + V_SYNC_WIDTH && scanline < V_BLANK;
  const Held null = vpulse ? HELD_NULL_PULSE : HELD_NULL_OFF;
  const Held before = held;
  held = HELD_OTHER;
  if (scanline == V_FRONT_PORCH || (backPorch && scanline % 4 == 0)) {
    putIsland(out, acr_island[vpulse]);
    return;
  }
  if (scanline == AVI_LINE) {
    putIsland(out, avi_island);
    return;
  }
  if (scanline == AUDIO_INFO_LINE) {
    putIsland(out, audio_info_island);
    return;
  }
  if (packets == Packets::NULL_ONLY || audio_due < PACKET_SAMPLES * LINE_HZ) {
    if (before != null) {
      putIsland(out, null_island[vpulse]);
    }
    held = null;
    return;
  }

  audio_due -= PACKET_SAMPLES * LINE_HZ;
  int16_t samples[PACKET_SAMPLES];
  for (uint32_t i = 0; i < PACKET_SAMPLES; i++) {
    samples[i] = tone_on ? tone_table[tone_phase] : 0;
    tone_phase = tone_phase + 1 == TONE_PERIOD ? 0 : tone_phase + 1;
  }
  hal::hdmi::Packet p;
  cs_frame = hal::hdmi::samplePacket(p, samples, cs_frame);
  uint32_t raw[hal::hdmi::ISLAND_WORDS];
  hal::hdmi::encodeIsland(raw, p, v);
  const uint32_t at = ISLAND_CLOCK / 2;
  splitIsland(raw, (*out)[0] + at, (*out)[1] + at, (*out)[2] + at);
}

// REPEAT: does the line after picture line `active` repeat it?
bool __not_in_flash_func(nextRepeats)(uint32_t active) {
  if (mode != Mode::REPEAT || active + 1 >= PIC_TOP + PIC_LINES) {
    return false;
  }
  uint32_t q = 0;
  hal::dvi::scaleRow(active + 1 - PIC_TOP, SRC_ROWS, PIC_LINES, &q);
  return q != 0;
}

const LaneLine *__not_in_flash_func(buildLine)(uint32_t line, uint32_t channel) {
  if (line < V_BLANK) {
    const uint32_t vp = inVsyncPulse(line) ? 1u : 0u;
    LaneLine *out = &blank_buf[vp][channel];
    writeIsland(out, held_blank[vp][channel], line, Packets::ANY);
    return out;
  }

  const uint32_t active = line - V_BLANK;
  if (mode == Mode::ONE_X) {
    const uint32_t b = freeBuffer(PIXEL_WORDS);
    encode1x(wide[active % WIDE_ROWS], &line_buf[b]);
    writeIsland(&line_buf[b], held_line[b], line, Packets::ANY);
    frame_encodes++;
    return &line_buf[b];
  }

  LaneLine *black = &black_buf[channel];
  if (active < PIC_TOP || active >= PIC_TOP + PIC_LINES) {
    writeIsland(black, held_black[channel], line, Packets::ANY);
    return black;
  }

  uint32_t q = 0;
  const uint32_t row = hal::dvi::scaleRow(active - PIC_TOP, SRC_ROWS, PIC_LINES, &q);
  if (mode == Mode::BASELINE) {
    hal::dvi::line2x(fb[row], q ? fb[row + 1] : fb[row], q, scratch, width, hal::dvi::Mirror::OFF);
    writeIsland(black, held_black[channel], line, Packets::ANY);
    frame_encodes++;
    return black;
  }
  if (mode == Mode::REPEAT && q) {
    return last_line;
  }

  const uint32_t b = freeBuffer(width);
  encode2x(fb[row], q ? fb[row + 1] : nullptr, &line_buf[b]);
  writeIsland(&line_buf[b], held_line[b], line, nextRepeats(active) ? Packets::NULL_ONLY : Packets::ANY);
  frame_encodes++;
  return &line_buf[b];
}

void __not_in_flash_func(scanoutIrq)(void) {
  const uint32_t start = m33_hw->dwt_cyccnt;
  const uint32_t done = dma_pong;
  dma_hw->ints0 = 1u << ch[done][0];
  dma_pong ^= 1u;
  audio_due += AUDIO_HZ;

  // lanes 1 and 2 finish a few cycles after lane 0: never rewrite a busy channel
  const LaneLine *src = buildLine(v_scanline, done);
  for (uint32_t lane = 0; lane < LANES; lane++) {
    dma_channel_hw_t *c = &dma_hw->ch[ch[done][lane]];
    while (c->ctrl_trig & DMA_CH0_CTRL_TRIG_BUSY_BITS) {
    }
    c->read_addr = (uintptr_t)(*src)[lane];
    c->transfer_count = LANE_WORDS;
  }
  last_line = src;

  v_scanline++;
  if (v_scanline == V_TOTAL) {
    v_scanline = 0;
    frames++;
    stats.frames++;
    stats.encodes += frame_encodes;
    frame_encodes = 0;
    mode = pending_mode;  // switch only while blank lines are in flight
    width = pending_width;
  }

  // words lane 0 still has to send of the line on air: the requeue deadline
  const uint32_t left = dma_hw->ch[ch[done ^ 1u][0]].transfer_count;
  const uint32_t cycles = m33_hw->dwt_cyccnt - start;
  stats.irqs++;
  stats.cycles += cycles;
  stats.max_cycles = cycles > stats.max_cycles ? cycles : stats.max_cycles;
  stats.min_left = left < stats.min_left ? left : stats.min_left;
  stats.underruns += left == 0 ? 1u : 0u;
}

enum class Kind : uint8_t { BLANK, ACTIVE };

// One line as HSTX raw words (one per pixel clock) after the layout in
// hdmi_line.h, split per lane: sync, data preamble, island slot (null
// island), and on active lines video preamble, guard band, black pixels.
void lineWords(LaneLine *out, Kind kind, bool vpulse) {
  using namespace hal::hstx;
  using namespace hal::hdmi;
  static uint32_t raw[LINE_CLOCKS];
  const uint32_t idle = vpulse ? SYNC_V0_H1 : SYNC_V1_H1;
  const uint32_t pulse = vpulse ? SYNC_V0_H0 : SYNC_V1_H0;
  const uint32_t syncEnd = H_FRONT_PORCH + H_SYNC_WIDTH;
  const uint32_t videoPreamble = H_BLANK - W_VIDEO_GUARD - W_PREAMBLE;

  for (uint32_t x = 0; x < LINE_CLOCKS; x++) {
    uint32_t w = idle;
    if (x >= H_FRONT_PORCH && x < syncEnd) {
      w = x < ISLAND_CLOCK ? (vpulse ? DATA_PREAMBLE_V0 : DATA_PREAMBLE_V1) : pulse;
    }
    if (kind == Kind::ACTIVE && x >= videoPreamble && x < H_BLANK) {
      w = x < H_BLANK - W_VIDEO_GUARD ? VIDEO_PREAMBLE : VIDEO_GUARD;
    }
    raw[x] = w;
  }
  hal::tmds::splitLanes(raw, LINE_CLOCKS, (*out)[0], (*out)[1], (*out)[2]);

  putIsland(out, null_island[vpulse]);
  if (kind == Kind::BLANK) {
    return;
  }
  for (uint32_t lane = 0; lane < LANES; lane++) {
    for (uint32_t i = PREFIX_WORDS; i < LANE_WORDS; i++) {
      (*out)[lane][i] = BLACK_PAIR;
    }
  }
}

void laneIsland(LaneIsland &out, const hal::hdmi::Packet &p, hal::hdmi::VSync v) {
  uint32_t raw[hal::hdmi::ISLAND_WORDS];
  hal::hdmi::encodeIsland(raw, p, v);
  splitIsland(raw, out[0], out[1], out[2]);
}

void initIslands(void) {
  using hal::hdmi::VSync;
  hal::hdmi::Packet p;
  hal::hdmi::nullPacket(p);
  laneIsland(null_island[0], p, VSync::OFF);
  laneIsland(null_island[1], p, VSync::PULSE);
  hal::hdmi::acrPacket(p, ACR_N, ACR_CTS);
  laneIsland(acr_island[0], p, VSync::OFF);
  laneIsland(acr_island[1], p, VSync::PULSE);
  hal::hdmi::aviInfoFrame(p);
  laneIsland(avi_island, p, VSync::OFF);
  hal::hdmi::audioInfoFrame(p);
  laneIsland(audio_info_island, p, VSync::OFF);

  for (uint32_t i = 0; i < TONE_PERIOD; i++) {
    tone_table[i] = (int16_t)(TONE_AMPLITUDE * sinf(2.0f * (float)M_PI * (float)i / (float)TONE_PERIOD));
  }
}

void initLines(void) {
  initIslands();
  for (uint32_t c = 0; c < 2; c++) {
    lineWords(&blank_buf[0][c], Kind::BLANK, false);
    lineWords(&blank_buf[1][c], Kind::BLANK, true);
    lineWords(&black_buf[c], Kind::ACTIVE, false);
    lineWords(&line_buf[c], Kind::ACTIVE, false);
    held_blank[0][c] = HELD_NULL_OFF;
    held_blank[1][c] = HELD_NULL_PULSE;
    held_black[c] = HELD_NULL_OFF;
    held_line[c] = HELD_NULL_OFF;
    built_width[c] = 0;
  }
}

uint16_t spi565(uint32_t rgb) {
  const uint16_t v = (uint16_t)((rgb >> 8 & 0xf800) | (rgb >> 5 & 0x07e0) | (rgb >> 3 & 0x001f));
  return hal::dvi::swap565(v);
}

// Static parts of the test picture: red, green, blue stripes, a frame on
// both widths (columns 239 and 255), colour bars in the 1x rows.
void drawPicture(void) {
  const uint16_t back = spi565(0x202040);
  const uint16_t white = spi565(0xffffff);
  const uint16_t stripes[3] = {spi565(0xff0000), spi565(0x00ff00), spi565(0x0000ff)};
  const uint32_t STRIPE = 32;

  for (uint32_t y = 0; y < SRC_ROWS; y++) {
    for (uint32_t x = 0; x < SRC_WIDTH; x++) {
      const bool edge = y == 0 || y == SRC_ROWS - 1 || x == 0 || x == 239 || x == SRC_WIDTH - 1;
      const bool stripe = y >= 16 && y < 96 && x >= 8 && x < 8 + 3 * STRIPE;
      fb[y][x] = edge ? white : stripe ? stripes[(x - 8) / STRIPE] : back;
    }
  }

  static const uint32_t BARS[8] = {0xffffff, 0xffff00, 0x00ffff, 0x00ff00,
                                   0xff00ff, 0xff0000, 0x0000ff, 0x000000};
  for (uint32_t y = 0; y < WIDE_ROWS; y++) {
    for (uint32_t x = 0; x < hal::hstx::H_ACTIVE; x++) {
      wide[y][x] = spi565(BARS[x / (hal::hstx::H_ACTIVE / 8)]);
    }
  }
}

// A 16x16 white box moving 1 px per frame through rows 136..151.
void moveBox(uint32_t frame) {
  const uint32_t BOX = 16, TOP = 136;
  const uint32_t span = SRC_WIDTH - 2 - BOX;
  const uint32_t x0 = 1 + frame % span;
  const uint16_t back = spi565(0x202040);
  const uint16_t white = spi565(0xffffff);

  for (uint32_t y = TOP; y < TOP + BOX; y++) {
    for (uint32_t x = 1; x < SRC_WIDTH - 1; x++) {
      fb[y][x] = (x >= x0 && x < x0 + BOX) ? white : (x == 239 ? white : back);
    }
  }
}

void padSetup(uint32_t pin) {
  // as libdvi: weak, slow edges against ringing through the 200R
  for (uint32_t p = pin; p < pin + 2; p++) {
    pio_gpio_init(pio, p);
    gpio_set_drive_strength(p, GPIO_DRIVE_STRENGTH_2MA);
    gpio_set_slew_rate(p, GPIO_SLEW_RATE_SLOW);
    gpio_set_input_enabled(p, false);
  }
}

void pioSetup(void) {
  pio_set_gpio_base(pio, PIO_GPIO_BASE);
  const uint32_t data_at = pio_add_program(pio, &tmds_data_program);
  const uint32_t clock_at = pio_add_program(pio, &tmds_clock_program);

  for (uint32_t lane = 0; lane < LANES; lane++) {
    const uint32_t pin = lane_pin[lane];
    pio_sm_config c = tmds_data_program_get_default_config(data_at);
    sm_config_set_sideset_pin_base(&c, pin);
    sm_config_set_out_shift(&c, true, true, SYMBOLS_PER_WORD);
    sm_config_set_fifo_join(&c, PIO_FIFO_JOIN_TX);
    sm_config_set_clkdiv_int_frac(&c, 1, 0);
    padSetup(pin);
    pio_sm_set_consecutive_pindirs(pio, lane, pin, 2, true);
    pio_sm_init(pio, lane, data_at, &c);
  }

  pio_sm_config c = tmds_clock_program_get_default_config(clock_at);
  sm_config_set_sideset_pin_base(&c, DVI_PIO_CK_PIN);
  sm_config_set_clkdiv_int_frac(&c, 1, 0);
  padSetup(DVI_PIO_CK_PIN);
  pio_sm_set_consecutive_pindirs(pio, CLOCK_SM, DVI_PIO_CK_PIN, 2, true);
  pio_sm_init(pio, CLOCK_SM, clock_at, &c);
}

void dmaSetup(void) {
  for (uint32_t lane = 0; lane < LANES; lane++) {
    ch[0][lane] = dma_claim_unused_channel(true);
    ch[1][lane] = dma_claim_unused_channel(true);
  }

  // ping and pong carry blank lines 0 and 1
  for (uint32_t lane = 0; lane < LANES; lane++) {
    for (uint32_t b = 0; b < 2; b++) {
      dma_channel_config c = dma_channel_get_default_config(ch[b][lane]);
      channel_config_set_chain_to(&c, ch[b ^ 1u][lane]);
      channel_config_set_dreq(&c, pio_get_dreq(pio, lane, true));
      dma_channel_configure(ch[b][lane], &c, &pio->txf[lane], blank_buf[0][b][lane], LANE_WORDS,
                            false);
    }
  }

  dma_hw->ints0 = (1u << ch[0][0]) | (1u << ch[1][0]);
  dma_hw->inte0 = (1u << ch[0][0]) | (1u << ch[1][0]);
  irq_set_exclusive_handler(DMA_IRQ_0, scanoutIrq);
  irq_set_priority(DMA_IRQ_0, PICO_HIGHEST_IRQ_PRIORITY);
  irq_set_enabled(DMA_IRQ_0, true);
  bus_ctrl_hw->priority = BUSCTRL_BUS_PRIORITY_DMA_W_BITS | BUSCTRL_BUS_PRIORITY_DMA_R_BITS;
}

// Channel values as the encoder sees them, MSB aligned (blue, green, red).
void channels(uint32_t v, uint8_t out[LANES]) {
  out[0] = (uint8_t)((v & 0x1fu) << 3);
  out[1] = (uint8_t)(((v >> 5) & 0x3fu) << 2);
  out[2] = (uint8_t)((v >> 11) << 3);
}

enum class Pairing : uint8_t { DOUBLED, ONE_X };

// All 65536 RGB565 values through the SIO encoder, in lines of 320 pairs
// (balance cleared per line, as the scanout does). Every symbol must decode
// to its channel. Doubled pixels must also equal the data-bits model of
// hal::tmds::encode; 1x pairs follow another balance rule (not modelled).
// Reports the largest 10-bit running balance within a line.
bool sioCheck(Pairing pairing) {
  const uint32_t LINE_PAIRS = hal::hstx::H_ACTIVE / 2;
  const uint32_t ctrl = SIO_RGB565 | (pairing == Pairing::DOUBLED ? SIO_TMDS_CTRL_PIX2_NOSHIFT_BITS : 0u);
  const char *name = pairing == Pairing::DOUBLED ? "doubled" : "1x";
  int32_t model[LANES] = {0, 0, 0};
  int32_t sum[LANES] = {0, 0, 0};
  int32_t drift = 0;

  for (uint32_t v = 0; v < 0x10000u; v++) {
    if (v % LINE_PAIRS == 0) {
      sio_hw->tmds_ctrl = ctrl | SIO_TMDS_CTRL_CLEAR_BALANCE_BITS;
      for (uint32_t lane = 0; lane < LANES; lane++) {
        model[lane] = sum[lane] = 0;
      }
    }

    const uint32_t second = pairing == Pairing::DOUBLED ? v : (v + 1) & 0xffffu;
    sio_hw->tmds_wdata = v | second << 16;
    const uint32_t words[LANES] = {sio_hw->tmds_peek_double_l0, sio_hw->tmds_peek_double_l1,
                                   sio_hw->tmds_peek_double_l2};
    uint8_t want[2][LANES];
    channels(v, want[0]);
    channels(second, want[1]);

    for (uint32_t lane = 0; lane < LANES; lane++) {
      for (uint32_t s = 0; s < 2; s++) {
        const uint32_t symbol = (words[lane] >> (s * hal::tmds::SYMBOL_BITS)) & hal::tmds::SYMBOL_MASK;
        const uint32_t expect = hal::tmds::encode(want[s][lane], &model[lane], hal::tmds::Balance::DATA_BITS);
        sum[lane] += hal::tmds::balance(symbol);
        drift = sum[lane] > drift ? sum[lane] : (-sum[lane] > drift ? -sum[lane] : drift);
        const bool decodes = hal::tmds::decode(symbol) == want[s][lane];
        const bool modelled = pairing != Pairing::DOUBLED || symbol == expect;
        if (decodes && modelled) {
          continue;
        }
        printf("SIO check: FAIL %s value %04x lane %u symbol %u %03x model %03x decodes %02x want %02x\n",
               name, (unsigned)v, (unsigned)lane, (unsigned)s, (unsigned)symbol, (unsigned)expect,
               (unsigned)hal::tmds::decode(symbol), (unsigned)want[s][lane]);
        return false;
      }
    }
  }
  printf("SIO check: %s ok, 10-bit balance within a line up to %d\n", name, (int)drift);
  return true;
}

void start(void) {
  // fill the FIFOs first, then start all four serialisers on the same clock
  dma_start_channel_mask((1u << ch[0][0]) | (1u << ch[0][1]) | (1u << ch[0][2]));
  for (uint32_t lane = 0; lane < LANES; lane++) {
    while (!pio_sm_is_tx_fifo_full(pio, lane)) {
    }
  }
  pio_enable_sm_mask_in_sync(pio, 0xfu);
}

void enableCycleCounter(void) {
  m33_hw->demcr |= M33_DEMCR_TRCENA_BITS;
  m33_hw->dwt_cyccnt = 0;
  m33_hw->dwt_ctrl |= M33_DWT_CTRL_CYCCNTENA_BITS;
}

// Keys on USB serial: 0..3 mode, w width 240 / 256, t test tone on / off.
void readKeys(void) {
  const int key = getchar_timeout_us(0);
  if (key >= '0' && key <= '3') {
    pending_mode = (Mode)(key - '0');
  }
  if (key == 't') {
    tone_on = !tone_on;
  }
  if (key == 'w') {
    pending_width = pending_width == 240 ? SRC_WIDTH : 240;
  }
}

// Once per second: mode, width, encoded lines per frame, IRQ cycles (mean,
// max), IRQ time per frame, fewest DMA words left on air at an IRQ exit.
void report(uint64_t us) {
  const uint32_t irq = save_and_disable_interrupts();
  const Stats s = stats;
  resetStats();
  restore_interrupts(irq);

  const uint32_t CYCLES_PER_10US = GALAGINO_CLOCK_KHZ / 100;
  const uint32_t fps10 = (uint32_t)((uint64_t)s.frames * 10000000u / us);
  const uint32_t frames = s.frames ? s.frames : 1;
  const uint32_t frame10us = s.cycles / frames / CYCLES_PER_10US;
  const uint32_t shownWidth = mode == Mode::ONE_X ? hal::hstx::H_ACTIVE : width;
  printf("fps %u.%u mode %u width %u lines %u avg %u max %u frame %u.%02u left %u underrun %u\n",
         (unsigned)(fps10 / 10), (unsigned)(fps10 % 10), (unsigned)mode, (unsigned)shownWidth,
         (unsigned)(s.encodes / frames), (unsigned)(s.irqs ? s.cycles / s.irqs : 0),
         (unsigned)s.max_cycles, (unsigned)(frame10us / 100), (unsigned)(frame10us % 100),
         (unsigned)s.min_left, (unsigned)s.underruns);
}

} // namespace

int main(void) {
  vreg_set_voltage(VREG_VOLTAGE_1_20);
  sleep_ms(2);
  set_sys_clock_khz(GALAGINO_CLOCK_KHZ, true);
  stdio_init_all();
  enableCycleCounter();

  // before video: the check needs the core's SIO encoder for itself
  sleep_ms(3000);  // USB serial up
  const bool pass = sioCheck(Pairing::DOUBLED) && sioCheck(Pairing::ONE_X);
  printf("SIO check: %s\n", pass ? "PASS" : "see above");

  drawPicture();
  initLines();
  resetStats();
  pioSetup();
  dmaSetup();
  start();

  uint32_t drawn = frames;
  uint64_t last_us = time_us_64();
  for (;;) {
    readKeys();
    const uint32_t now = frames;
    if (now != drawn) {
      moveBox(now);
      drawn = now;
    }

    const uint64_t now_us = time_us_64();
    if (now_us - last_us >= 1000000u) {
      report(now_us - last_us);
      last_us = now_us;
    }
  }
}
