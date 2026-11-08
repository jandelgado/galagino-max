#ifndef FM_COMMON_H
#define FM_COMMON_H

#include <stdint.h>

// Yamaha FM operator tables and helpers shared by the OPN (Ym2203Fm) and OPL
// (Ym3526Fm) ports of ymfm.
namespace fm {

// abs_sin_attenuation: 4.8 log attenuation of 1/4 sine
extern const uint16_t SIN_TABLE[256];
// attenuation_to_volume: mantissas for the 8 fractional attenuation bits
extern const uint16_t POWER_TABLE[256];
// attenuation_increment: 4-bit steps per 6-bit rate and 3-bit index
extern const uint32_t INCREMENT_TABLE[64];

static inline uint32_t bits(uint32_t v, int start, int count) {
  return (v >> start) & ((1u << count) - 1);
}

static inline int32_t clampOut(int32_t v, int32_t lo, int32_t hi) {
  return v < lo ? lo : (v > hi ? hi : v);
}

// effective_rate: KSR added unless the raw rate is 0, max 63
static inline uint8_t effectiveRate(uint32_t raw, uint32_t ksr) {
  if (raw == 0) {
    return 0;
  }
  return raw + ksr > 63 ? 63 : raw + ksr;
}

// roundtrip_fp: through the 10.3 floating point DAC and back
static inline int16_t roundtripFp(int32_t value) {
  if (value < -32768) {
    return -32768;
  }
  if (value > 32767) {
    return 32767;
  }
  const uint32_t scan = (uint32_t)(value ^ (value >> 31)) << 17;
  const int clz = scan == 0 ? 32 : __builtin_clz(scan);
  int exponent = 7 - clz;
  if (exponent < 1) {
    exponent = 1;
  }
  exponent -= 1;
  return (int16_t)((value >> exponent) << exponent);
}

} // namespace fm

#endif
