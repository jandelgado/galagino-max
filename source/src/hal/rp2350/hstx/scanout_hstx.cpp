// HSTX DVI scanout (dvi/scanout.h). Timing, command lists and the ping-pong
// DMA follow pico-examples hstx/dvi_out_hstx_encoder (BSD-3-Clause, Raspberry Pi); the
// pin mapping loop follows pico-galagino's pico_hdmi/video_output.c (GPLv3).
#ifdef HAL_RP2350
#include "../../../config.h"  // the board profile selects the backend
#ifdef HAL_VIDEO_DVI_HSTX
#include "../dvi/dvi_video.h"
#include "../dvi/scanout.h"
#include <stdio.h>
#include <string.h>
#include <hardware/clocks.h>
#include <hardware/dma.h>
#include <hardware/gpio.h>
#include <hardware/irq.h>
#include <hardware/structs/bus_ctrl.h>
#include <hardware/structs/hstx_ctrl.h>
#include <hardware/structs/hstx_fifo.h>
#include <hardware/sync.h>
#include <pico/time.h>
#include "../../hal_attr.h"
#include "../dvi/timing.h"
#include "hdmi_line.h"
#ifdef HAL_AUDIO_DVI
#include "../dvi/audio_dvi.h"
#include "../dvi/island_schedule.h"
#endif

namespace hal {

namespace {

using namespace hstx;

// 640x480 60 Hz (CEA-861 VIC 1): 25.2 MHz pixel clock, 10 bits per pixel
// and lane, two bits per HSTX clock: clk_hstx = 126 MHz.
const uint32_t HSTX_HZ = 126000000;
using dvi::V_FRONT_PORCH;
using dvi::V_SYNC_WIDTH;
using dvi::V_BLANK;
using dvi::V_TOTAL;
const uint32_t V_ACTIVE = dvi::OUT_LINES;
const uint32_t HSTX_FIRST_PIN = 12;

// Command lists, padded with NOPs to at least the HSTX FIFO size so the DMA
// does not ping-pong too fast for the IRQ.
uint32_t vblank_vsync_off[] = {
  CMD_RAW_REPEAT | H_FRONT_PORCH, SYNC_V1_H1,
  CMD_RAW_REPEAT | H_SYNC_WIDTH, SYNC_V1_H0,
  CMD_RAW_REPEAT | (H_BACK_PORCH + H_ACTIVE), SYNC_V1_H1,
  CMD_NOP
};
uint32_t vblank_vsync_on[] = {
  CMD_RAW_REPEAT | H_FRONT_PORCH, SYNC_V0_H1,
  CMD_RAW_REPEAT | H_SYNC_WIDTH, SYNC_V0_H0,
  CMD_RAW_REPEAT | (H_BACK_PORCH + H_ACTIVE), SYNC_V0_H1,
  CMD_NOP
};
#ifndef HAL_AUDIO_DVI
uint32_t vactive_line[] = {
  CMD_RAW_REPEAT | H_FRONT_PORCH, SYNC_V1_H1, CMD_NOP,
  CMD_RAW_REPEAT | H_SYNC_WIDTH, SYNC_V1_H0, CMD_NOP,
  CMD_RAW_REPEAT | H_BACK_PORCH, SYNC_V1_H1,
  CMD_TMDS | H_ACTIVE
};
#endif

const uint32_t LINE_WORDS = H_ACTIVE / 2;
// The IRQ requeues a channel while the other one sends the next transfer,
// so every transfer must take long enough to send. An active line is one
// transfer (sync/porch commands, then the pixels); a short command list
// right after pixels would leave well under 1 us, so the last active line
// carries the first blank line as its tail.
#ifdef HAL_AUDIO_DVI
// HDMI: every line carries a data island (hdmi_line.h)
const uint32_t HEADER_WORDS = hdmi::ACTIVE_WORDS;
#else
const uint32_t HEADER_WORDS = count_of(vactive_line);
#endif
const uint32_t ACTIVE_WORDS = HEADER_WORDS + LINE_WORDS;
const uint32_t TAIL_WORDS = count_of(vblank_vsync_off);

// memset lives in flash: the IRQ clears with this loop from RAM
__attribute__((optimize("no-tree-loop-distribute-patterns")))
HAL_FAST_CODE void clearWords(uint32_t *words, uint32_t n) {
  for (uint32_t i = 0; i < n; i++) {
    words[i] = 0;
  }
}

// Ping-pong line buffers: the IRQ builds line n + 1 while line n is sent.
uint32_t line_buf[2][ACTIVE_WORDS + TAIL_WORDS];
uint16_t built_width[2];
uint32_t black_line[2][ACTIVE_WORDS + TAIL_WORDS];

#ifdef HAL_AUDIO_DVI
// HDMI audio (island_schedule.h): the IRQ encodes a sample packet on every
// line one is due. Precomputed islands per vsync level (hdmi::VSync).
using hdmi::Held;
using hdmi::Island;
uint32_t blank_buf[2][hdmi::BLANK_WORDS];
uint32_t null_island[2][hdmi::ISLAND_WORDS];
uint32_t acr_island[2][hdmi::ISLAND_WORDS];
uint32_t avi_island[hdmi::ISLAND_WORDS];
uint32_t audio_info_island[hdmi::ISLAND_WORDS];
Held held_line[2];
Held held_black[2];
Held held_blank[2];
hdmi::IslandSchedule schedule;
#endif

int ch_ping;
int ch_pong;
bool pong;
uint32_t v_scanline = 2;  // ping and pong are queued before the first IRQ

// stop() runs on the video core: it masks the IRQ and waits until a handler
// running on the other core is done (both flags set before read).
volatile bool irq_busy;
volatile bool resyncing;

// both channels queued with blank lines, as at start
void queueBlankLines() {
  dma_channel_hw_t *ping = &dma_hw->ch[ch_ping];
  dma_channel_hw_t *pongCh = &dma_hw->ch[ch_pong];
  ping->read_addr = (uintptr_t)vblank_vsync_off;
  ping->transfer_count = count_of(vblank_vsync_off);
  pongCh->read_addr = (uintptr_t)vblank_vsync_off;
  pongCh->transfer_count = count_of(vblank_vsync_off);
  pong = false;
  v_scanline = 2;
}

// EN low stops the HSTX but keeps the FIFO's words. Words left from an
// aborted line would start the new stream mid-command: the expander reads
// pixels as commands, the DMA runs about 2.3x fast for good. Drains the FIFO
// into the running HSTX with NOPs past the longest command (12-bit count)
// the expander may be in, so it stops on a command boundary.
void drainHstx() {
  const uint32_t MAX_COUNT = 4096, FIFO_WORDS = 8;
  const uint32_t NOPS = MAX_COUNT + FIFO_WORDS;
  const uint32_t TIMEOUT_US = 2000; // takes 0.35-0.6 ms
  const uint32_t start = time_us_32();
  uint32_t pushed = 0;
  while (pushed < NOPS || !(hstx_fifo_hw->stat & HSTX_FIFO_STAT_EMPTY_BITS)) {
    if (time_us_32() - start > TIMEOUT_US) {
#ifdef DEBUG_TIMING
      static uint32_t timeouts;
      timeouts++;
      printf("DVI: HSTX drain timeout %u\n", (unsigned)timeouts);
#endif
      break; // halted HSTX: no hang
    }
    if (pushed < NOPS && !(hstx_fifo_hw->stat & HSTX_FIFO_STAT_FULL_BITS)) {
      hstx_fifo_hw->fifo = CMD_NOP;
      pushed++;
    }
  }
}

#ifdef HAL_AUDIO_DVI
HAL_FAST_CODE void copyIsland(uint32_t *out, const uint32_t *island) {
  for (uint32_t i = 0; i < hdmi::ISLAND_WORDS; i++) {
    out[i] = island[i];
  }
}

// Data island of blank line `scanline` (0 .. V_BLANK - 1) or of an active
// line (V_BLANK and up), as island_schedule.h picks it.
HAL_FAST_CODE void writeIsland(uint32_t *out, Held &held, uint32_t scanline) {
  const bool vpulse = dvi::inVsyncPulse(scanline);
  switch (hdmi::pickIsland(schedule, scanline, held)) {
  case Island::KEEP:
    return;
  case Island::NULL_PACKET:
    copyIsland(out, null_island[vpulse]);
    return;
  case Island::ACR:
    copyIsland(out, acr_island[vpulse]);
    return;
  case Island::AVI:
    copyIsland(out, avi_island);
    return;
  case Island::AUDIO_INFO:
    copyIsland(out, audio_info_island);
    return;
  case Island::SAMPLES:
    break;
  }

  hdmi::Packet p;
  hdmi::nextSamples(schedule, p, hdmi::audioRing);
  hdmi::encodeIsland(out, p, vpulse ? hdmi::VSync::PULSE : hdmi::VSync::OFF);
}

void encodeIslands() {
  hdmi::Packet p;
  hdmi::nullPacket(p);
  hdmi::encodeIsland(null_island[0], p, hdmi::VSync::OFF);
  hdmi::encodeIsland(null_island[1], p, hdmi::VSync::PULSE);
  hdmi::acrPacket(p, hdmi::ACR_N, hdmi::ACR_CTS);
  hdmi::encodeIsland(acr_island[0], p, hdmi::VSync::OFF);
  hdmi::encodeIsland(acr_island[1], p, hdmi::VSync::PULSE);
  hdmi::aviInfoFrame(p);
  hdmi::encodeIsland(avi_island, p, hdmi::VSync::OFF);
  hdmi::audioInfoFrame(p);
  hdmi::encodeIsland(audio_info_island, p, hdmi::VSync::OFF);
}
#endif

// Pixels of `l` into line_buf[buffer] (a picture or native line).
HAL_FAST_CODE void buildLine(const DviVideo::Line &l, uint32_t buffer) {
  // a new width leaves pixels in what is now border: clear once
  uint32_t *out = line_buf[buffer] + HEADER_WORDS;
  if (built_width[buffer] != l.width) {
    clearWords(out, LINE_WORDS);
    built_width[buffer] = l.width;
  }
  if (l.kind == DviVideo::Line::Kind::LATE) {
    return;
  }

  if (l.kind == DviVideo::Line::Kind::NATIVE || DVI_SCALE == 1) {
    dvi::line1x(l.a, out + (LINE_WORDS - l.width / 2) / 2, l.width, l.flip);
    return;
  }
  dvi::line2x(l.a, l.b, l.q, out + (LINE_WORDS - l.width) / 2, l.width, l.flip);
}

HAL_FAST_CODE void scanoutLine() {
  // pong: the channel that just finished, now queued two transfers ahead
  const int chNum = pong ? ch_pong : ch_ping;
  dma_channel_hw_t *ch = &dma_hw->ch[chNum];
  dma_hw->intr = 1u << chNum;
  pong = !pong;

#ifdef HAL_AUDIO_DVI
  hdmi::scheduleLine(schedule);
#endif
  if (v_scanline < V_BLANK) {
    const bool vpulse = v_scanline >= V_FRONT_PORCH && v_scanline < V_FRONT_PORCH + V_SYNC_WIDTH;
#ifdef HAL_AUDIO_DVI
    // the requeued channel's own buffer: the other channel is sending its own
    uint32_t *buf = blank_buf[chNum == ch_pong];
    hdmi::lineHeader(buf, hdmi::Line::BLANK, vpulse ? hdmi::VSync::PULSE : hdmi::VSync::OFF);
    writeIsland(buf + hdmi::ISLAND_AT, held_blank[chNum == ch_pong], v_scanline);
    ch->read_addr = (uintptr_t)buf;
    ch->transfer_count = hdmi::BLANK_WORDS;
#else
    ch->read_addr = (uintptr_t)(vpulse ? vblank_vsync_on : vblank_vsync_off);
    ch->transfer_count = count_of(vblank_vsync_off);
#endif
  } else {
    // requeue first, then build: the line before this one is being sent
    const uint32_t line = v_scanline - V_BLANK;
    const DviVideo::Line l = DviVideo::line(line);
    const bool inPicture = l.kind != DviVideo::Line::Kind::BORDER;
    uint32_t *buf = inPicture ? line_buf[line & 1] : black_line[line & 1];
    ch->read_addr = (uintptr_t)buf;
    ch->transfer_count = ACTIVE_WORDS + (line == V_ACTIVE - 1 ? TAIL_WORDS : 0);
#ifdef HAL_AUDIO_DVI
    writeIsland(buf + hdmi::ISLAND_AT, inPicture ? held_line[line & 1] : held_black[line & 1], v_scanline);
#endif
    if (inPicture) {
      buildLine(l, line & 1);
    }
    DviVideo::lineDone(l, line);
  }

  v_scanline = v_scanline + 1;
  if (v_scanline < V_TOTAL) {
    return;
  }
  // blank line 0 went out as the tail of the last active line
  v_scanline = 1;
#ifdef HAL_AUDIO_DVI
  hdmi::scheduleLine(schedule);
#endif

  // vblank: every line of the frame is built, the next frame starts
  DviVideo::frameDone();
}

HAL_FAST_CODE void irq() {
  irq_busy = true;
  __dmb();
  if (resyncing) {
    dma_hw->intr = (1u << ch_ping) | (1u << ch_pong);
  } else {
    scanoutLine();
  }
  __dmb();
  irq_busy = false;
}

} // namespace

namespace scanout {

void begin() {
  for (uint32_t b = 0; b < 2; b++) {
#ifdef HAL_AUDIO_DVI
    hdmi::lineHeader(line_buf[b], hdmi::Line::ACTIVE, hdmi::VSync::OFF);
    hdmi::lineHeader(black_line[b], hdmi::Line::ACTIVE, hdmi::VSync::OFF);
#else
    for (uint32_t i = 0; i < HEADER_WORDS; i++) {
      line_buf[b][i] = black_line[b][i] = vactive_line[i];
    }
#endif
    for (uint32_t i = 0; i < TAIL_WORDS; i++) {
      line_buf[b][ACTIVE_WORDS + i] = black_line[b][ACTIVE_WORDS + i] = vblank_vsync_off[i];
    }
  }
#ifdef HAL_AUDIO_DVI
  encodeIslands();
#endif
  // two bits per HSTX clock: 252 Mbit/s per lane from a 252 MHz clk_sys
  clock_configure_int_divider(clk_hstx, 0, CLOCKS_CLK_HSTX_CTRL_AUXSRC_VALUE_CLK_SYS,
                              clock_get_hz(clk_sys), 2);
  if (clock_get_hz(clk_hstx) != HSTX_HZ) {
    printf("DVI: clk_hstx %u Hz, expected %u (clk_sys must be 252 MHz)\n",
           (unsigned)clock_get_hz(clk_hstx), (unsigned)HSTX_HZ);
  }

  // TMDS encoder for RGB565: lane 2 red (15:11), 1 green (10:5), 0 blue
  // (4:0), each rotated so its MSB lands on bit 7; two pixels per word.
  hstx_ctrl_hw->expand_tmds =
      4 << HSTX_CTRL_EXPAND_TMDS_L2_NBITS_LSB | 8 << HSTX_CTRL_EXPAND_TMDS_L2_ROT_LSB |
      5 << HSTX_CTRL_EXPAND_TMDS_L1_NBITS_LSB | 3 << HSTX_CTRL_EXPAND_TMDS_L1_ROT_LSB |
      4 << HSTX_CTRL_EXPAND_TMDS_L0_NBITS_LSB | 29 << HSTX_CTRL_EXPAND_TMDS_L0_ROT_LSB;
  hstx_ctrl_hw->expand_shift =
      2 << HSTX_CTRL_EXPAND_SHIFT_ENC_N_SHIFTS_LSB | 16 << HSTX_CTRL_EXPAND_SHIFT_ENC_SHIFT_LSB |
      1 << HSTX_CTRL_EXPAND_SHIFT_RAW_N_SHIFTS_LSB | 0 << HSTX_CTRL_EXPAND_SHIFT_RAW_SHIFT_LSB;

  // clock period 5 HSTX cycles, pop the expander every 5, shift 2 bits per cycle
  hstx_ctrl_hw->csr = 0;
  hstx_ctrl_hw->csr = HSTX_CTRL_CSR_EXPAND_EN_BITS | 5u << HSTX_CTRL_CSR_CLKDIV_LSB |
                      5u << HSTX_CTRL_CSR_N_SHIFTS_LSB | 2u << HSTX_CTRL_CSR_SHIFT_LSB |
                      HSTX_CTRL_CSR_EN_BITS;

  // pairs from the board profile: P on the given pin, N on the next one
  const uint32_t ck = HSTX_CK_PIN - HSTX_FIRST_PIN;
  hstx_ctrl_hw->bit[ck] = HSTX_CTRL_BIT0_CLK_BITS;
  hstx_ctrl_hw->bit[ck + 1] = HSTX_CTRL_BIT0_CLK_BITS | HSTX_CTRL_BIT0_INV_BITS;
  const uint32_t lanePin[3] = {HSTX_D0_PIN, HSTX_D1_PIN, HSTX_D2_PIN};
  for (uint32_t lane = 0; lane < 3; lane++) {
    // even bits in the first half of each HSTX cycle, odd bits in the second
    const uint32_t bit = lanePin[lane] - HSTX_FIRST_PIN;
    const uint32_t sel = (lane * 10) << HSTX_CTRL_BIT0_SEL_P_LSB |
                         (lane * 10 + 1) << HSTX_CTRL_BIT0_SEL_N_LSB;
    hstx_ctrl_hw->bit[bit] = sel;
    hstx_ctrl_hw->bit[bit + 1] = sel | HSTX_CTRL_BIT0_INV_BITS;
  }
  for (uint32_t pin = HSTX_FIRST_PIN; pin < HSTX_FIRST_PIN + 8; pin++) {
    gpio_set_function(pin, GPIO_FUNC_HSTX);
  }

  // two channels, each chained to the other; the IRQ requeues the one that
  // finished while the other runs
  ch_ping = dma_claim_unused_channel(true);
  ch_pong = dma_claim_unused_channel(true);
  dma_channel_config c = dma_channel_get_default_config(ch_ping);
  channel_config_set_chain_to(&c, ch_pong);
  channel_config_set_dreq(&c, DREQ_HSTX);
  dma_channel_configure(ch_ping, &c, &hstx_fifo_hw->fifo, vblank_vsync_off,
                        count_of(vblank_vsync_off), false);
  c = dma_channel_get_default_config(ch_pong);
  channel_config_set_chain_to(&c, ch_ping);
  channel_config_set_dreq(&c, DREQ_HSTX);
  dma_channel_configure(ch_pong, &c, &hstx_fifo_hw->fifo, vblank_vsync_off,
                        count_of(vblank_vsync_off), false);

  dma_hw->ints0 = (1u << ch_ping) | (1u << ch_pong);
  dma_hw->inte0 = (1u << ch_ping) | (1u << ch_pong);
  bus_ctrl_hw->priority = BUSCTRL_BUS_PRIORITY_DMA_W_BITS | BUSCTRL_BUS_PRIORITY_DMA_R_BITS;
}

void enableIrq() {
  irq_set_exclusive_handler(DMA_IRQ_0, irq);
  irq_set_priority(DMA_IRQ_0, PICO_HIGHEST_IRQ_PRIORITY);
  irq_set_enabled(DMA_IRQ_0, true);
}

void start() {
  dma_channel_start(ch_ping);
}

// After pico-galagino's hstx_resync.
void stop() {
  const uint32_t both = (1u << ch_ping) | (1u << ch_pong);
  resyncing = true;
  __dmb();
  hw_clear_bits(&dma_hw->inte0, both);
  while (irq_busy) {
  }

  // RP2350-E5: clear EN on both channels before the abort, else the chained
  // partner can re-trigger the aborted channel with stale config
  hw_clear_bits(&dma_hw->ch[ch_ping].al1_ctrl, DMA_CH0_CTRL_TRIG_EN_BITS);
  hw_clear_bits(&dma_hw->ch[ch_pong].al1_ctrl, DMA_CH0_CTRL_TRIG_EN_BITS);
  dma_channel_abort(ch_ping);
  dma_channel_abort(ch_pong);

  // empty FIFO, then EN low resets the shifter and clock generator
  drainHstx();
  hw_clear_bits(&hstx_ctrl_hw->csr, HSTX_CTRL_CSR_EN_BITS);
  dma_hw->ints0 = both;
  hw_set_bits(&dma_hw->ch[ch_ping].al1_ctrl, DMA_CH0_CTRL_TRIG_EN_BITS);
  hw_set_bits(&dma_hw->ch[ch_pong].al1_ctrl, DMA_CH0_CTRL_TRIG_EN_BITS);
  queueBlankLines();
  built_width[0] = built_width[1] = 0xffff;
}

void restart() {
  const uint32_t both = (1u << ch_ping) | (1u << ch_pong);
  hw_set_bits(&hstx_ctrl_hw->csr, HSTX_CTRL_CSR_EN_BITS);
  hw_set_bits(&dma_hw->inte0, both);
  __dmb();
  resyncing = false;
  dma_channel_start(ch_ping);
}

#ifdef HAL_AUDIO_DVI
uint32_t underruns() {
  return schedule.underruns;
}
#endif

} // namespace scanout

} // namespace hal

#endif // HAL_VIDEO_DVI_HSTX
#endif // HAL_RP2350
