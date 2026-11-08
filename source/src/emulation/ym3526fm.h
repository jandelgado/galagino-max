#ifndef YM3526FM_H
#define YM3526FM_H

#include <stdint.h>

// Synth part of a Yamaha YM3526 (OPL): 9 channels of 2 operators, rhythm
// mode, AM/PM LFOs, one mono output. Port of ymfm's OPL engine (BSD-3-Clause,
// Copyright Aaron Giles), integer math kept 1:1 so one clock() equals one
// ymfm ym3526::generate() sample at the native rate (clock / 72). Timers,
// status and IRQ live in Ym3526 (emulation core); CSM is not emulated (no
// traced game sets it).
class Ym3526Fm {
public:
  // chip clock in Hz (Ikari, Athena, TNK III: 4 MHz; Bubble Bobble: 3 MHz)
  explicit Ym3526Fm(uint32_t clock = 4000000) : clock_hz(clock) {}

  // both cores stopped
  void reset();

  // host tests: apply a synth register write ($08, $20-$F5) now
  void applyWrite(uint8_t reg, uint8_t value);

  // one native sample (ymfm ym3526::generate)
  int16_t clock();
  uint32_t fmRate() const { return clock_hz / NATIVE_DIVIDER; }

private:
  static const uint32_t NATIVE_DIVIDER = 72; // prescale 4 x 18 operators
  static const uint8_t CHANNELS = 9;
  static const uint8_t OPS = 18;

  enum EgState : uint8_t { EG_ATTACK = 1, EG_DECAY, EG_SUSTAIN, EG_RELEASE };

  struct Op {
    uint32_t phase;      // 10.10
    uint32_t phase_step; // cached without PM
    uint16_t env;        // attenuation 0..0x3ff
    uint16_t total_level; // TL << 3 plus key scale level
    uint16_t sustain;
    uint8_t offset;      // register offset: reg 0x20 + offset etc.
    uint8_t state;
    uint8_t key_state;
    uint8_t keyon_live;  // bit 0 channel key, bit 1 rhythm key
    uint8_t multiple;    // x.1
    uint8_t rate[EG_RELEASE + 1];
  };

  struct Channel {
    int16_t feedback[2];
    int16_t feedback_in;
  };

  uint32_t clock_hz;
  uint8_t regs[256];
  Op op[OPS];
  Channel ch[CHANNELS];
  uint32_t env_counter;
  uint32_t noise_lfsr;
  uint16_t lfo_am_counter;
  uint16_t lfo_pm_counter;
  uint8_t lfo_am;
  uint16_t active;  // channel bit set: some operator still sounds
  bool modified;    // a register changed since the last prepare()
  uint16_t prepare_count;

  void advance(uint32_t ticks);
  int16_t mix();
  void keyon(uint8_t c, uint8_t ops, uint8_t type);
  uint8_t reg(uint8_t base, const Op &o) const { return regs[base + o.offset]; }
  uint32_t blockFreq(uint8_t c) const;
  void prepare();
  void cacheOp(uint8_t c, Op &o);
  void keystate(Op &o, uint8_t on);
  void envelope(Op &o, uint32_t counter);
  uint32_t phaseStep(uint8_t c, const Op &o, int32_t pm) const;
  int32_t volume(const Op &o, uint32_t phase) const;
  int32_t output(uint8_t c);
  int32_t rhythm(uint8_t c);
};

#endif
