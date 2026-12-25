#ifndef AY8910_H
#define AY8910_H

#include <stdint.h>
#include <string.h>
#include "audio_mix.h"

// General Instrument AY-3-8910 PSG, also the SSG part of the YM2203: three
// square-wave tones, a noise LFSR and one envelope generator. The CPU's
// writes go to write() on the emulation core, render() reads the registers
// (R0-R15) on the audio core. The I/O ports R14 / R15 are plain storage.
// Output at the chip's own scale, up to +-(3 * 15 * gain), not clipped.
class Ay8910 {
public:
  static const int REG_COUNT = 16;

  static const uint8_t NO_PERIOD0_ENV = 1;  // envelope mode does not play period 0 tones (Gyruss)

  // Volume steps as on the chip (logarithmic) instead of linear; same peak.
  // Needed where the SSG is mixed with FM.
  static const uint8_t LOG_VOLUME = 2;

  // clock_hz: chip clock, tone = clock / (16 * period)
  // gain: output per volume step
  Ay8910(uint32_t clock_hz, uint8_t gain, uint8_t flags = 0);

  void write(uint8_t reg, uint8_t value) {
    regs[reg] = value;
    if (reg == ENV_SHAPE) {
      shape_writes++;
    }
  }
  uint8_t read(uint8_t reg) const { return regs[reg]; }
  // /RESET: all registers 0
  void reset(void) { memset(regs, 0, sizeof(regs)); }

  template <int N>
  static void resetBank(Ay8910 (&chips)[N]) {
    for (Ay8910 &chip : chips) {
      chip.reset();
    }
  }

  // may run on the other core than render(): one aligned write
  void setClock(uint32_t clock_hz) { step = ((uint64_t)clock_hz << FRAC) / (8 * SAMPLE_HZ); }

  void render(int16_t *out, int n);

  // scale voice ch by g / 16 (16 = 1.0), e.g. MCR SSIO duty-cycle volume
  void setChannelGain(int ch, uint8_t g) { chanGain[ch] = gain * g / 16; }

  // one-pole low-pass on voice ch, 0 Hz = off (RC filters of the Konami sound board)
  void setLowpass(int ch, uint16_t hz);

  // sum of count chips
  static void renderBank(Ay8910 *chips, int count, int16_t *out, int n) {
    chips[0].render(out, n);
    for (int c = 1; c < count; c++) {
      int16_t part[AUDIO_CHUNK];
      chips[c].render(part, n);
      audioAdd(out, part, n);
    }
  }

  template <int N>
  static void renderBank(Ay8910 (&chips)[N], int16_t *out, int n) {
    renderBank(chips, N, out, n);
  }

private:
  static const uint8_t ENV_SHAPE = 13;  // R13
  static const int TONES = 3;
  static const int NOISE = 3;  // index of the noise generator in cnt/period
  static const int ENV_MAX = 15;
  static const int SAMPLE_HZ = 24000;
  static const int ALPHA_SHIFT = 15;    // low-pass coefficient in Q15
  static const int LOWPASS_SHIFT = 8;   // low-pass state keeps 8 fractional bits
  static const int FRAC = 14;           // fractional bits; 2 x envelope period needs 17 integer bits
  static const int NOISE_ONLY = 2;  // enable[] with the noise bit set, tone bit clear

  int32_t amplitude(int ch, int level) const;
  void stepEnvelope(void);

  // written by the emulation core. shape_writes: each write of R13 restarts
  // the envelope, also with the same shape
  uint8_t regs[REG_COUNT] = {};
  uint8_t shape_writes = 0;

  uint32_t step;  // counter units (clock / 8) per output sample, 18.14
  uint8_t gain;
  uint8_t flags;
  int32_t lowpassAlpha[3] = {0, 0, 0};
  int32_t lowpassState[3] = {0, 0, 0};
  int16_t chanGain[3];  // per-voice output per volume step
  int volume[TONES] = {0, 0, 0};
  int enable[TONES] = {0, 0, 0};  // bit 0 tone, bit 1 noise
  bool envelope[TONES] = {false, false, false};
  int toggle[TONES] = {1, 1, 1};
  // counters and their limits, 18.14
  uint32_t cnt[TONES + 1] = {0, 0, 0, 0};
  uint32_t period[TONES + 1] = {0, 0, 0, 2 << FRAC};
  uint32_t noise_rng = 1;
  uint32_t env_counter = 0;
  uint32_t env_ticks = 1 << FRAC;  // one envelope step
  uint8_t env_shape = 0xff;   // none yet: the first render sets it
  uint8_t env_writes = 0;     // shape_writes as of the last restart
  int env_step = 0;           // ENV_MAX down to 0; level = step ^ attack
  int env_attack = 0;         // 0 (decay) or ENV_MAX (attack)
  int env_hold = 0;
  int env_alternate = 0;
  int env_holding = 0;
};

#endif
