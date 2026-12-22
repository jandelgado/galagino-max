#ifndef HAL_RP2350_LANE_LINE_H
#define HAL_RP2350_LANE_LINE_H

// One 640x480 line as the PIO scanout sends it: per lane 400 words of two
// 10-bit symbols (tmds_lane.h), after the HSTX line layout (hdmi_line.h):
//
//   clock 0       16         24       60      112          150   160        800
//         | porch | preamble | island | hsync | back porch | pre+guard | 640 px |
//         |<------------------ header: 80 words ------------------->|<- body: 320 ->|
//
// Two clocks per lane word: the island starts at word 12, pixels at 80.
// DMA sends a line as two transfers per lane: the header (sync, preambles,
// island) from a buffer per line kind, the body from the encoded picture
// or, on blank and black lines, one repeated word (blankBody, BLACK_PAIR).
//
// Control and island symbols are fixed per line kind; the scanout IRQ only
// encodes the picture (encodeRow) and rewrites the island slot. No SDK
// dependencies, so host tests cover it (with a model of the SIO encoder).

#include <stdint.h>
#include "../../hal_attr.h"
#include "../dvi/dvi_line.h"
#include "../dvi/hdmi_packet.h"
#include "../hstx/hdmi_line.h"
#include "tmds_lane.h"

namespace hal {
namespace pio {

const uint32_t LANES = 3;
const uint32_t H_BLANK = hstx::H_FRONT_PORCH + hstx::H_SYNC_WIDTH + hstx::H_BACK_PORCH;
const uint32_t PREFIX_WORDS = H_BLANK / 2;          // lane words before the pixels
const uint32_t PIXEL_WORDS = hstx::H_ACTIVE / 2;    // lane words of 640 pixels
const uint32_t ISLAND_CLOCK = hstx::H_FRONT_PORCH + hdmi::W_PREAMBLE;
const uint32_t ISLAND_LANE_WORDS = hdmi::ISLAND_WORDS / 2;

// Black as the SIO encoder sends it from a cleared balance (both symbols
// decode to 0; 0x2ff would decode to 0xfe).
const uint32_t BLACK_PAIR = tmds::lanePair(0x100, 0x3ff);

typedef uint32_t LaneHeader[LANES][PREFIX_WORDS];
typedef uint32_t LaneBody[LANES][PIXEL_WORDS];
typedef uint32_t LaneIsland[LANES][ISLAND_LANE_WORDS];

static inline HAL_FAST_CODE void putIsland(LaneHeader &out, const LaneIsland &island) {
  for (uint32_t lane = 0; lane < LANES; lane++) {
    for (uint32_t i = 0; i < ISLAND_LANE_WORDS; i++) {
      out[lane][ISLAND_CLOCK / 2 + i] = island[lane][i];
    }
  }
}

// A packet encoded straight into the island slot (sample packets, IRQ).
static inline HAL_FAST_CODE void putPacket(LaneHeader &out, const hdmi::Packet &p, hdmi::VSync v) {
  uint32_t raw[hdmi::ISLAND_WORDS];
  hdmi::encodeIsland(raw, p, v);
  const uint32_t at = ISLAND_CLOCK / 2;
  tmds::splitLanes(raw, hdmi::ISLAND_WORDS, out[0] + at, out[1] + at, out[2] + at);
}

static inline void laneIsland(LaneIsland &out, const hdmi::Packet &p, hdmi::VSync v) {
  uint32_t raw[hdmi::ISLAND_WORDS];
  hdmi::encodeIsland(raw, p, v);
  tmds::splitLanes(raw, hdmi::ISLAND_WORDS, out[0], out[1], out[2]);
}

// HSTX raw word of header clock `x`: sync, and with `null` (HDMI) the data
// preamble, on active lines the video preamble and guard band; without it
// plain DVI control periods.
static inline uint32_t controlWord(uint32_t x, hdmi::Line kind, hdmi::VSync v, const LaneIsland *null) {
  using namespace hstx;
  const bool vpulse = v == hdmi::VSync::PULSE;
  const uint32_t syncEnd = H_FRONT_PORCH + H_SYNC_WIDTH;
  const uint32_t videoPreamble = H_BLANK - hdmi::W_VIDEO_GUARD - hdmi::W_PREAMBLE;

  if (null && kind == hdmi::Line::ACTIVE && x >= videoPreamble) {
    return x < H_BLANK - hdmi::W_VIDEO_GUARD ? hdmi::VIDEO_PREAMBLE : hdmi::VIDEO_GUARD;
  }
  if (x < H_FRONT_PORCH || x >= syncEnd) {
    return vpulse ? SYNC_V0_H1 : SYNC_V1_H1;
  }
  if (null && x < ISLAND_CLOCK) {
    return vpulse ? hdmi::DATA_PREAMBLE_V0 : hdmi::DATA_PREAMBLE_V1;
  }
  return vpulse ? SYNC_V0_H0 : SYNC_V1_H0;
}

// The header of a line kind, with the `null` island (HDMI) in its slot.
static inline void headerWords(LaneHeader &out, hdmi::Line kind, hdmi::VSync v, const LaneIsland *null) {
  for (uint32_t i = 0; i < PREFIX_WORDS; i++) {
    const uint32_t pair[2] = {controlWord(2 * i, kind, v, null), controlWord(2 * i + 1, kind, v, null)};
    tmds::splitLanes(pair, 2, out[0] + i, out[1] + i, out[2] + i);
  }
  if (null) {
    putIsland(out, *null);
  }
}

// The word a blank line's body repeats on `lane`: sync idle.
static inline uint32_t blankBody(uint32_t lane, hdmi::VSync v) {
  const uint32_t raw = v == hdmi::VSync::PULSE ? hstx::SYNC_V0_H1 : hstx::SYNC_V1_H1;
  const uint32_t symbol = (raw >> (lane * tmds::SYMBOL_BITS)) & tmds::SYMBOL_MASK;
  return tmds::lanePair(symbol, symbol);
}

// A picture `built` words wide leaves pixels outside a narrower `width`:
// only that rest goes black (a full clear came within 42 words of the
// requeue deadline). Widths in words: 2x, one pixel per word.
static inline HAL_FAST_CODE void clearBorder(LaneBody &out, uint32_t built, uint32_t width) {
  if (built <= width) {
    return;
  }
  const uint32_t from = (PIXEL_WORDS - built) / 2;
  const uint32_t keep = (PIXEL_WORDS - width) / 2;
  const uint32_t side = keep - from;
  for (uint32_t lane = 0; lane < LANES; lane++) {
    for (uint32_t i = 0; i < side; i++) {
      out[lane][from + i] = BLACK_PAIR;
      out[lane][keep + width + i] = BLACK_PAIR;
    }
  }
}

// Row `a` (SPI byte order, `width` pixels, even) doubled into the centre of
// the body, averaged with row `b` if there is one. Enc: start() clears the
// balance, put(pair, l0, l1, l2) writes two words per lane for a native
// pixel pair (pixel x low).
template <class Enc>
static inline HAL_FAST_CODE void encodeRow(LaneBody &out, const uint16_t *a, const uint16_t *b,
                                           uint32_t width, dvi::Mirror flip, Enc &enc) {
  const uint32_t first = (PIXEL_WORDS - width) / 2;
  uint32_t *l0 = out[0] + first;
  uint32_t *l1 = out[1] + first;
  uint32_t *l2 = out[2] + first;
  enc.start();
  if (flip == dvi::Mirror::ON) {
    for (uint32_t x = 0; x < width; x += 2) {
      uint32_t pair = dvi::pairAt(a, width - 2 - x);
      if (b) {
        pair = dvi::avgPair(pair, dvi::pairAt(b, width - 2 - x));
      }
      enc.put(pair >> 16 | pair << 16, l0, l1, l2);
    }
    return;
  }
  if (b) {
    for (uint32_t x = 0; x < width; x += 2) {
      enc.put(dvi::avgPair(dvi::pairAt(a, x), dvi::pairAt(b, x)), l0, l1, l2);
    }
    return;
  }
  for (uint32_t x = 0; x < width; x += 2) {
    enc.put(dvi::pairAt(a, x), l0, l1, l2);
  }
}

const uint32_t NO_BUFFER = 2;

// Buffer (0 ping, 1 pong) whose lane 0 transfer finished, from the DMA
// interrupt status: the software toggle goes stale after a spurious entry
// (an IRQ left pending over a resync). NO_BUFFER: nothing finished.
static inline HAL_FAST_CODE uint32_t finishedBuffer(uint32_t ints, uint32_t ping_bit,
                                                    uint32_t pong_bit, uint32_t expected) {
  const uint32_t bit[2] = {ping_bit, pong_bit};
  if (ints & bit[expected]) {
    return expected;
  }
  if (ints & bit[expected ^ 1u]) {
    return expected ^ 1u;
  }
  return NO_BUFFER;
}

} // namespace pio
} // namespace hal

#endif // HAL_RP2350_LANE_LINE_H
