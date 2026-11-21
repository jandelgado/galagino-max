#ifndef BIQUAD_H
#define BIQUAD_H

#include <stdint.h>

// MAME filter2 (bilinear, pre-warped) in fixed point: coefficients Q28,
// signal in volts << 20 (callers' scale). Used by the discrete sound
// paths of Pole Position and the Namco 52xx.
struct Biquad {
  enum Type : uint8_t { LOWPASS, HIGHPASS, BANDPASS };
  int32_t a1, a2, b0, b1, b2;
  int32_t x1, x2, y1, y2;

  // designHz: the rate the coefficients are computed for
  void setup(Type type, float fc, float d, float gain, double designHz);
  // op-amp multipole band pass (MAME opamp_m_bandpass_setup)
  void opampBandpass(float r1, float r2, float r3, float c1, float c2, double designHz);
  void reset() { x1 = x2 = y1 = y2 = 0; }

  int32_t step(int32_t x) {
    const int64_t acc = -(int64_t)a1 * y1 - (int64_t)a2 * y2 + (int64_t)b0 * x + (int64_t)b1 * x1 +
                        (int64_t)b2 * x2;
    const int32_t y = (int32_t)(acc >> 28);
    x2 = x1;
    x1 = x;
    y2 = y1;
    y1 = y;
    return y;
  }
};

#endif
