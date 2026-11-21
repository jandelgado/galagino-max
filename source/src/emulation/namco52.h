#ifndef NAMCO52_H
#define NAMCO52_H

#include <atomic>
#include <stdint.h>

#include "biquad.h"

// Namco 52xx sample player, the pre-MCU model of MAME namco52 (as
// QUALIFIER core/polepos_sound.c, aedile, 0BSD): 4-bit samples from the
// 52xx ROM through the board's 4-bit DAC, high pass and low pass.
//
//   emulation core: write(n) --> audio core: add(): sample n nibble by
//   nibble (low first), DAC -> HP -> LP -> clip -> out
//
// ROM: sample n spans table[n - 1] .. table[n], low bytes at 0x00, high
// bytes at 0x10. The DAC ladder (100k / 47k / 22k / 10k at 4 V) is the same
// on every board; the filters and level are the board's.
class Namco52 {
public:
  struct Board {
    double vRef;                  // subtracted from the DAC output, volts
    float hpHz, hpDamp;           // DISCRETE_FILTER2 high pass
    float lpHz, lpDamp, lpGain;   // DISCRETE_FILTER2 low pass
    double clipLo, clipHi;        // filter output limits (op-amp rails), volts
    double gain;                  // volts -> galagino's scale
    uint8_t samplesPerNibble;     // 24 kHz output samples per nibble
  };

  explicit Namco52(const Board &board);

  void attach(const uint8_t *rom, uint16_t bytes);

  // emulation core: sample 1-15, 0 is no command
  void write(uint8_t cmd);

  // audio core: adds the playing sample to out
  void add(int16_t *out, int n);

private:
  const uint8_t samplesPerNibble;
  const uint8_t *rom = nullptr;
  uint16_t romBytes = 0;

  std::atomic<uint8_t> cmd{0};

  // audio core
  int32_t dac[16];            // DAC output - vRef, Q20 volts
  int32_t clipLo, clipHi;
  int32_t gain;
  uint16_t start = 0;
  uint16_t nibbles = 0;       // 0: idle
  uint16_t pos = 0;
  uint8_t phase = 0;          // output samples into the nibble
  Biquad hp, lp;
};

#endif
