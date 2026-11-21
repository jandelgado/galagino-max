#include "biquad.h"

#include <math.h>

void Biquad::setup(Type type, float fc, float d, float gain, double designHz) {
  const double two_over_t = 2.0 * designHz;
  const double w = designHz * 2.0 * tan(M_PI * fc / designHz);
  const double den = two_over_t * two_over_t + d * w * two_over_t + w * w;
  double c0 = 0, c1 = 0, c2 = 0;
  switch (type) {
    case LOWPASS: c0 = c2 = w * w / den; c1 = 2 * c0; break;
    case HIGHPASS: c0 = c2 = two_over_t * two_over_t / den; c1 = -2 * c0; break;
    case BANDPASS: c0 = d * w * two_over_t / den; c2 = -c0; break;
  }
  const double q = 1 << 28;
  a1 = (int32_t)(2.0 * (-two_over_t * two_over_t + w * w) / den * q);
  a2 = (int32_t)((two_over_t * two_over_t - d * w * two_over_t + w * w) / den * q);
  b0 = (int32_t)(c0 * gain * q);
  b1 = (int32_t)(c1 * gain * q);
  b2 = (int32_t)(c2 * gain * q);
  reset();
}

// op-amp multipole band pass (MAME opamp_m_bandpass_setup)
void Biquad::opampBandpass(float r1, float r2, float r3, float c1, float c2, double designHz) {
  const double gain = r2 / (r1 + r2);
  const double r_in = 1.0 / (1.0 / r1 + 1.0 / r2);
  const double fc = 1.0 / (2 * M_PI * sqrt(r_in * r3 * c1 * c2));
  const double d = (c1 + c2) / sqrt(r3 / r_in * c1 * c2);
  setup(BANDPASS, (float)fc, (float)d, (float)(gain * -r3 / r_in * c2 / (c1 + c2)), designHz);
}
