#ifndef HAL_RP2350_TMDS_LANE_H
#define HAL_RP2350_TMDS_LANE_H

// TMDS lane words for a PIO serialiser: one 32-bit word per lane carries
// two 10-bit symbols, the first in bits 0..9 (the serialiser shifts right,
// bit 0 leaves first). HSTX words carry one symbol of all three lanes per
// pixel clock instead; splitLanes() converts the static parts (sync,
// preambles, data islands) built for HSTX. The reference encoder (DVI 1.0,
// figure 3-5) checks the RP2350 SIO TMDS encoder. No SDK dependencies, so
// host tests cover it.
//
//   HSTX raw word:  | -- | lane 2 (20..29) | lane 1 (10..19) | lane 0 (0..9) |
//   lane word:      | -- | second symbol (10..19) | first symbol (0..9) |

#include <stdint.h>

namespace hal {
namespace tmds {

const uint32_t SYMBOL_BITS = 10;
const uint32_t SYMBOL_MASK = (1u << SYMBOL_BITS) - 1;
const uint32_t LINE_CLOCKS = 800;
const uint32_t LANE_WORDS = LINE_CLOCKS / 2;

static inline int32_t ones(uint32_t v) {
  return (int32_t)__builtin_popcount(v);
}

// Ones minus zeros of the 10 bits of a symbol.
static inline int32_t balance(uint32_t symbol) {
  return 2 * ones(symbol & SYMBOL_MASK) - (int32_t)SYMBOL_BITS;
}

// What the running disparity counts: all 10 bits (DVI 1.0), or only the 8
// data bits, as the RP2350 SIO encoder does (measured on the chip: black
// comes out as 0x100, 0x3ff forever, +2 bits per pair).
enum class Balance : uint8_t { DVI, DATA_BITS };

// Data symbol of d; *disparity is the lane's running disparity.
static inline uint32_t encode(uint8_t d, int32_t *disparity, Balance balance = Balance::DVI) {
  const int32_t header = balance == Balance::DVI ? 2 : 0;
  // Stage 1: transition minimising, XNOR when d has many ones.
  const int32_t n1d = ones(d);
  const bool xnor = n1d > 4 || (n1d == 4 && (d & 1) == 0);
  uint32_t qm = d & 1u;
  for (uint32_t i = 1; i < 8; i++) {
    const uint32_t prev = (qm >> (i - 1)) & 1u;
    const uint32_t bit = (d >> i) & 1u;
    qm |= (xnor ? (~(prev ^ bit) & 1u) : (prev ^ bit)) << i;
  }
  const uint32_t q8 = xnor ? 0u : 1u;
  qm |= q8 << 8;

  // Stage 2: DC balance, invert the low 8 bits when that pulls the
  // running disparity towards 0.
  const int32_t n1 = ones(qm & 0xffu);
  const int32_t diff = n1 - (8 - n1);
  if (*disparity == 0 || diff == 0) {
    const uint32_t low = q8 ? (qm & 0xffu) : (~qm & 0xffu);
    *disparity += q8 ? diff : -diff;
    return ((q8 ^ 1u) << 9) | (q8 << 8) | low;
  }

  const bool invert = (*disparity > 0 && diff > 0) || (*disparity < 0 && diff < 0);
  if (invert) {
    *disparity += header * (int32_t)q8 - diff;
    return (1u << 9) | (q8 << 8) | (~qm & 0xffu);
  }
  *disparity += -header * (int32_t)(q8 ^ 1u) + diff;
  return (q8 << 8) | (qm & 0xffu);
}

// Data byte of a data symbol.
static inline uint8_t decode(uint32_t symbol) {
  uint32_t q = symbol & 0xffu;
  if (symbol & (1u << 9)) {
    q = ~q & 0xffu;
  }
  const bool xorStage = (symbol & (1u << 8)) != 0;
  uint32_t d = q & 1u;
  for (uint32_t i = 1; i < 8; i++) {
    uint32_t bit = ((q >> i) ^ (q >> (i - 1))) & 1u;
    if (!xorStage) {
      bit ^= 1u;
    }
    d |= bit << i;
  }
  return (uint8_t)d;
}

static inline uint32_t lanePair(uint32_t first, uint32_t second) {
  return first | (second << SYMBOL_BITS);
}

// n (even) HSTX raw words to n / 2 words per lane.
static inline void splitLanes(const uint32_t *raw, uint32_t n, uint32_t *lane0, uint32_t *lane1,
                              uint32_t *lane2) {
  for (uint32_t i = 0; i < n; i += 2) {
    const uint32_t a = raw[i];
    const uint32_t b = raw[i + 1];
    lane0[i / 2] = lanePair(a & SYMBOL_MASK, b & SYMBOL_MASK);
    lane1[i / 2] = lanePair((a >> SYMBOL_BITS) & SYMBOL_MASK, (b >> SYMBOL_BITS) & SYMBOL_MASK);
    lane2[i / 2] = lanePair((a >> (2 * SYMBOL_BITS)) & SYMBOL_MASK,
                            (b >> (2 * SYMBOL_BITS)) & SYMBOL_MASK);
  }
}

} // namespace tmds
} // namespace hal

#endif
