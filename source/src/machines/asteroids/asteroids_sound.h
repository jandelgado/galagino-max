#ifndef ASTEROIDS_SOUND_H
#define ASTEROIDS_SOUND_H

#include <stdint.h>
#include "../../emulation/discrete.h"

// Asteroids sound registers in machineBase::soundregs, written by the
// machine, read by the discrete sound renderer.
enum : uint8_t {
  AST_SND_LATCH = 0,       // audio latch 0x3c00-0x3c07, bit n = output n
  AST_SND_THUMP = 1,       // 0x3a00: b0-3 frequency, b4 enable
  AST_SND_EXPLODE = 2,     // 0x3600: b2-5 volume, b6-7 pitch
  AST_SND_NOISE_RESET = 3, // incremented on every 0x3e00 write
};

// audio latch outputs (MAME asteroid_sound)
enum : uint8_t {
  AST_LATCH_SAUCER = 0x01,
  AST_LATCH_SAUCER_FIRE = 0x02,
  AST_LATCH_SAUCER_LARGE = 0x04,
  AST_LATCH_THRUST = 0x08,
  AST_LATCH_SHIP_FIRE = 0x10,
  AST_LATCH_LIFE = 0x20,
};

// Noise circuits, the same on Asteroids and Asteroids Deluxe: a 16 bit LFSR
// feeds the thrust filters and the explosion's sample and hold.
class AsteroidsNoise {
public:
  explicit AsteroidsNoise(float thrust_gain) : thrust_gain(thrust_gain) { reset(); }
  void reset();
  // one sample added to v; regs: AST_SND_*
  float step(const uint8_t *regs, float v);

private:
  float explode_step(uint8_t reg, float noise);

  const float thrust_gain;
  discrete::Noise noise;
  uint8_t explode_count;
  float explode_hold;
  discrete::LowPass thrust_lp1, thrust_lp2, explode_lp;
  discrete::BandPass thrust_bp;
};

// Asteroids discrete sound (MAME atari/asteroid_a.cpp, asteroid_discrete)
// as a small synthesizer: 24 kHz mono, output +-511 like the other
// renderers. Voice levels follow MAME's relative gain table.
class AsteroidsSound {
public:
  AsteroidsSound();
  void reset();
  void render(const uint8_t *regs, int16_t *out, int n);

private:
  // 555 based fire sound: falling frequency, decaying amplitude
  struct Fire {
    float f_start, f_end, f_step, amp, decay; // set()
    float f, env, phase;                      // running
    void set(float f_start, float f_end, float amp, float tau);
    float step(bool on);
  };

  float thump_step(uint8_t reg);
  float saucer_step(uint8_t latch);

  AsteroidsNoise noise;
  uint16_t thump_count;
  bool thump_high;
  float lfo_phase, saucer_phase;
  Fire ship_fire, saucer_fire;
  uint8_t life_count;
  discrete::LowPass thump_lp;
};

#endif
