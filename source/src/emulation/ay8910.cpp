#include "ay8910.h"
#include "../hal/hal_attr.h"

Ay8910::Ay8910(uint32_t clock_hz, uint8_t gain, uint8_t flags)
    : gain(gain), flags(flags), chanGain{gain, gain, gain} {
  setClock(clock_hz);
}

// ymfm ssg_engine s_amplitudes[2 * level + 1], scaled so that level 15 is
// 15 linear steps, in 1/256 steps
static const uint16_t LOG_STEPS[16] = {0, 33, 52, 72, 103, 137, 196, 261,
                                       374, 503, 722, 969, 1408, 1912, 2807, 3840};

inline int32_t Ay8910::amplitude(int ch, int level) const {
  return flags & LOG_VOLUME ? (chanGain[ch] * LOG_STEPS[level] + 128) >> 8 : chanGain[ch] * level;
}

void HAL_HOT_CODE Ay8910::render(int16_t *out, int n) {
  // Unheard noise stands still: at period 0, the value games leave there
  // when they use no noise, it costs up to 5 shifts per sample.
  bool noiseHeard = false;
  for (int c = 0; c < TONES; c++) {
    period[c] = (uint32_t)(regs[2 * c] + 256 * (regs[2 * c + 1] & 0x0f)) << FRAC;  // 12 bit
    enable[c] = (((regs[7] >> c) & 1) | ((regs[7] >> (c + 2)) & 2)) ^ 3;
    volume[c] = regs[8 + c];
    noiseHeard |= (enable[c] & 2) && volume[c];
    envelope[c] = ((volume[c] & 0x10) == 0x10) && !(flags & NO_PERIOD0_ENV);
  }
  // the shift register advances every second period; 0 counts as 1, as on the chip
  const uint8_t noise_period = regs[6] & 0x1f;  // 5 bit
  period[NOISE] = (uint32_t)(noise_period ? noise_period : 1) << (FRAC + 1);
  // MAME: one step per 2 x period ticks of clock / 8 (AY8910 m_step = 2),
  // every tick for period 0
  const uint16_t env_period = regs[11] + 256 * regs[12];
  env_ticks = env_period ? (uint32_t)env_period << (FRAC + 1) : 1 << FRAC;

  // a write of R13 restarts the envelope (MAME envelope_t::set_shape);
  // Continue = 0 maps to the Continue = 1 shape that holds at 0. The shape
  // is compared too: the count may arrive before the value.
  const uint8_t writes = shape_writes;
  const uint8_t shape = regs[ENV_SHAPE] & 0x0f;
  if (writes != env_writes || shape != env_shape) {
    env_writes = writes;
    env_shape = shape;
    env_attack = (shape & 0x04) ? ENV_MAX : 0;
    env_hold = (shape & 0x08) ? (shape & 0x01) : 1;
    env_alternate = (shape & 0x08) ? (shape & 0x02) : env_attack;
    env_counter = 0;
    env_step = ENV_MAX;
    env_holding = 0;
  }

  for (int i = 0; i < n; i++) {
    int16_t value = 0;
    stepEnvelope();

    if (noiseHeard) {
      cnt[NOISE] += step;
      while (cnt[NOISE] >= period[NOISE]) {
        cnt[NOISE] -= period[NOISE];
        noise_rng ^= (((noise_rng & 1) ^ ((noise_rng >> 3) & 1)) << 17);
        noise_rng >>= 1;
      }
    }

    for (int c = 0; c < TONES; c++) {
      int32_t sample = 0;

      // noise only: the tone period does not matter
      const bool active = period[c] || envelope[c] || enable[c] == NOISE_ONLY;
      if (active && volume[c] && enable[c]) {
        // bit 4 of the volume register selects the envelope
        const int level = (volume[c] & 0x10) ? (env_step ^ env_attack) : (volume[c] & 0x0f);
        // a tone above Nyquist averages to its level (MAME resamples it), so
        // the envelope alone shapes the wave (Juno First: period 0, shape 14)
        const bool toneAudible = period[c] >= step;
        if (level > 0) {
          int16_t bit = 1;
          if ((enable[c] & 1) && toneAudible) {
            bit &= (toggle[c] > 0) ? 1 : 0;
          }
          if (enable[c] & 2) {
            bit &= (noise_rng & 1) ? 1 : 0;
          }
          if (bit == 0) {
            bit = -1;
          }
          sample = bit * amplitude(c, level);
        }
        if (toneAudible) {
          cnt[c] += step;
          while (cnt[c] >= period[c]) {
            cnt[c] -= period[c];
            toggle[c] = -toggle[c];
          }
        }
      }

      if (lowpassAlpha[c]) {
        lowpassState[c] += (((sample << LOWPASS_SHIFT) - lowpassState[c]) * lowpassAlpha[c]) >> ALPHA_SHIFT;
        sample = lowpassState[c] >> LOWPASS_SHIFT;
      }
      value += sample;
    }
    out[i] = value;
  }
}

void Ay8910::setLowpass(int ch, uint16_t hz) {
  if (hz == 0) {
    lowpassAlpha[ch] = 0;
    lowpassState[ch] = 0;
    return;
  }
  // one-pole RC, backward Euler: alpha = x / (1 + x), x = 2 pi fc / fs
  const float x = 6.2831853f * hz / SAMPLE_HZ;
  lowpassAlpha[ch] = (int32_t)((1 << ALPHA_SHIFT) * x / (1.0f + x));
}

void HAL_HOT_CODE Ay8910::stepEnvelope(void) {
  if (env_holding) {
    return;
  }
  env_counter += step;
  while (env_counter >= env_ticks && !env_holding) {
    env_counter -= env_ticks;
    env_step--;
    if (env_step >= 0) {
      continue;
    }
    if (env_hold) {
      if (env_alternate) {
        env_attack ^= ENV_MAX;
      }
      env_holding = 1;
      env_step = 0;
      continue;
    }
    if (env_alternate) {
      env_attack ^= ENV_MAX;
    }
    env_step &= ENV_MAX;
  }
}
