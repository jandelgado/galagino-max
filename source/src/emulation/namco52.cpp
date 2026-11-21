#include "namco52.h"

#include "../hal/hal_attr.h"

// own namespace: host tests compile several sound sources as one unit
namespace n52 {
static const double OUTPUT_HZ = 24000;
static const int SIG_Q = 20;                  // filter signal: volts << SIG_Q
static const double VOLT = 1 << SIG_Q;
static const double DAC_ON = 4.0;
static const double LADDER[4] = {100e3, 47e3, 22e3, 10e3};
static const uint8_t TABLE_HI = 0x10;
static const uint8_t CMD_MASK = 0x0f;
} // namespace n52

Namco52::Namco52(const Board &b)
    : samplesPerNibble(b.samplesPerNibble),
      clipLo((int32_t)(b.clipLo * n52::VOLT)),
      clipHi((int32_t)(b.clipHi * n52::VOLT)),
      gain((int32_t)(b.gain + 0.5)) {
  double g = 0;
  for (int bit = 0; bit < 4; bit++) {
    g += 1.0 / n52::LADDER[bit];
  }
  for (int i = 0; i < 16; i++) {
    double cur = 0;
    for (int bit = 0; bit < 4; bit++) {
      cur += (i >> bit & 1) ? n52::DAC_ON / n52::LADDER[bit] : 0;
    }
    dac[i] = (int32_t)((cur / g - b.vRef) * n52::VOLT);
  }
  hp.setup(Biquad::HIGHPASS, b.hpHz, b.hpDamp, 1, n52::OUTPUT_HZ);
  lp.setup(Biquad::LOWPASS, b.lpHz, b.lpDamp, b.lpGain, n52::OUTPUT_HZ);
}

void Namco52::attach(const uint8_t *r, uint16_t bytes) {
  rom = r;
  romBytes = bytes;
}

void Namco52::write(uint8_t v) {
  v &= n52::CMD_MASK;
  if (v) {
    cmd.store(v, std::memory_order_release);
  }
}

void HAL_HOT_CODE Namco52::add(int16_t *out, int n) {
  const uint8_t c = cmd.exchange(0, std::memory_order_acquire);
  if (c) {
    const uint16_t first = rom[c - 1] | rom[c - 1 + n52::TABLE_HI] << 8;
    uint16_t end = rom[c] | rom[c + n52::TABLE_HI] << 8;
    end = end > romBytes ? romBytes : end;
    start = first;
    nibbles = end > first ? (uint16_t)((end - first) * 2) : 0;
    pos = 0;
    phase = 0;
    hp.reset();
    lp.reset();
  }

  for (int i = 0; i < n && nibbles; i++) {
    const uint8_t b = rom[start + (pos >> 1)];
    const uint8_t nibble = (pos & 1) ? b >> 4 : b & 0x0f;
    int32_t y = lp.step(hp.step(dac[nibble]));
    y = y > clipHi ? clipHi : (y < clipLo ? clipLo : y);
    out[i] += (int16_t)((y * gain) >> n52::SIG_Q);

    if (++phase < samplesPerNibble) {
      continue;
    }
    phase = 0;
    if (++pos >= nibbles) {
      nibbles = 0;
    }
  }
}
