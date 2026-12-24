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
#pragma GCC unroll 6
    for (uint32_t i = 0; i < ISLAND_LANE_WORDS; i++) {
      out[lane][ISLAND_CLOCK / 2 + i] = island[lane][i];
    }
  }
}

// Nibbles of a lane at two clocks from byte i of the four subpackets
// (subpacket k in byte k): its bits 0 and 2 at bit k and k + 4. The
// multiply gathers bits 8k and 8k + 4 in the top byte, without carries.
static inline HAL_FAST_CODE uint32_t islandPair(uint32_t v) {
  const uint32_t bits = v & 0x05050505u;
  return (((bits | (bits << 2)) & 0x11111111u) * 0x01020408u) >> 24;
}

// hdmi::encodeIsland() straight into lane words: the IRQ sends a sample
// packet every 2-3 lines.
static inline HAL_FAST_CODE void encodeLanes(uint32_t *l0, uint32_t *l1, uint32_t *l2, const hdmi::Packet &p,
                                             hdmi::VSync vsync) {
  using hdmi::TERC4_PAIR;
  const uint32_t hv = vsync == hdmi::VSync::PULSE ? 0 : 0x22;  // sync levels at both clocks
  const uint32_t end = ISLAND_LANE_WORDS - 1;
  l0[0] = l0[end] = TERC4_PAIR[0xcc | hv];
  l1[0] = l1[end] = l2[0] = l2[end] = tmds::lanePair(hdmi::DATA_GUARD_BAND, hdmi::DATA_GUARD_BAND);

  // lane 0: two header bits a word, bit 3 marks every clock but the first
  const uint32_t header[4] = {TERC4_PAIR[0x88 | hv], TERC4_PAIR[0x8c | hv], TERC4_PAIR[0xc8 | hv],
                              TERC4_PAIR[0xcc | hv]};
  uint32_t h = p.header[0] | (p.header[1] << 8) | (p.header[2] << 16) | ((uint32_t)p.header[3] << 24);
  l0[1] = TERC4_PAIR[0x80 | hv | ((h & 1) << 2) | ((h & 2) << 5)];
  for (uint32_t w = 2; w < end; w++) {
    h >>= 2;
    l0[w] = header[h & 3];
  }

  // lanes 1 and 2: even and odd bits of the subpacket bytes
  l1++;
  l2++;
  for (uint32_t i = 0; i < 8; i++) {
    const uint32_t v = p.sub[0][i] | (p.sub[1][i] << 8) | (p.sub[2][i] << 16) | ((uint32_t)p.sub[3][i] << 24);
    *l1++ = TERC4_PAIR[islandPair(v)];
    *l2++ = TERC4_PAIR[islandPair(v >> 1)];
    *l1++ = TERC4_PAIR[islandPair(v >> 4)];
    *l2++ = TERC4_PAIR[islandPair(v >> 5)];
  }
}

// A packet encoded straight into the island slot (sample packets, IRQ).
static inline HAL_FAST_CODE void putPacket(LaneHeader &out, const hdmi::Packet &p, hdmi::VSync v) {
  const uint32_t at = ISLAND_CLOCK / 2;
  encodeLanes(out[0] + at, out[1] + at, out[2] + at, p, v);
}

static inline void laneIsland(LaneIsland &out, const hdmi::Packet &p, hdmi::VSync v) {
  encodeLanes(out[0], out[1], out[2], p, v);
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
#pragma GCC unroll 4
    for (uint32_t x = 0; x < width; x += 2) {
      enc.put(dvi::avgPair(dvi::pairAt(a, x), dvi::pairAt(b, x)), l0, l1, l2);
    }
    return;
  }
#pragma GCC unroll 4
  for (uint32_t x = 0; x < width; x += 2) {
    enc.put(dvi::pairAt(a, x), l0, l1, l2);
  }
}

// Which of the two picture buffers a line sends. A line that repeats the row
// above sends that line's buffer again instead of encoding the same pixels:
//
//   line     n     n+1   n+2   n+3
//   row      A     A     B     C        encoded once each
//   buffer   0     0     1     0
//
// A new row goes to the buffer the line before does not use: that line is
// still on air while this one is built.
class PictureBuffers {
public:
  // Moves on to picture line `line` showing row `a` (`weight` != 0: blended
  // with the next one, never repeated). True: encode it into index().
  __attribute__((always_inline)) bool next(uint32_t line, const uint16_t *a, uint32_t weight, uint32_t width,
                                           dvi::Mirror flip) {
    const bool repeats = weight == 0 && a == row && line == last + 1 && width == row_width && flip == row_flip;
    last = line;
    if (repeats) {
      return false;
    }
    row = weight ? nullptr : a;
    row_width = width;
    row_flip = flip;
    buffer ^= 1u;
    return true;
  }

  __attribute__((always_inline)) uint32_t index() const { return buffer; }

private:
  const uint16_t *row = nullptr; // in the buffer, nullptr: none or blended
  uint32_t last = 0;             // line of the last call
  uint32_t row_width = 0;
  uint32_t buffer = 0;
  dvi::Mirror row_flip = dvi::Mirror::OFF;
};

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
