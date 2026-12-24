#ifndef YM3526FM_H
#define YM3526FM_H

#include <atomic>
#include <stdint.h>

#include "../hal/hal_attr.h"

// Hot YM3526 code, in RAM: from flash the synth's speed on the ESP32 video
// core depends on the link layout (Ikari 60 -> 53 Hz). GAME_NO_IRAM (remote
// builds) keeps it in flash: the Pico 2 W remote build needs the RAM for its
// Arena, the ESP32 one the IRAM for WiFi.
#ifdef GAME_NO_IRAM
#define YM3526_HOT
#else
#define YM3526_HOT HAL_FAST_CODE
#endif

// Synth part of a Yamaha YM3526 (OPL): 9 channels of 2 operators, rhythm
// mode, AM/PM LFOs, one mono output. Port of ymfm's OPL engine (BSD-3-Clause,
// Copyright Aaron Giles), integer math kept 1:1 so one clock() equals one
// ymfm ym3526::generate() sample at the native rate (clock / 72). Timers,
// status and IRQ live in Ym3526 (emulation core); CSM is not emulated (no
// traced game sets it).
//
//   emulation core (sound CPU)      audio core
//   writeData ---------------> ring --> render(): apply writes, then
//   writeMark() after a slice           advance() by the native ticks of
//                                       each output sample, mix() once
//
// Without marks render() applies every queued write. With marks it applies
// the writes up to the next mark only: one mark per render() call keeps the
// sound CPU's timing inside a frame.
class Ym3526Fm {
public:
  static const uint16_t RING_SIZE = 256;

  // chip clock in Hz (Ikari, Athena, TNK III: 4 MHz; Bubble Bobble: 3 MHz)
  explicit Ym3526Fm(uint32_t clock = 4000000) : clock_hz(clock) {}

  // both cores stopped
  void reset();

  // emulation core: synth register write ($08, $20-$F5), queued
  void writeData(uint8_t reg, uint8_t value);
  // emulation core: the writes so far belong to the next render() call
  void writeMark();
  uint16_t dropped() const { return dropped_; } // queue overflows

  // audio core: adds n samples at out_rate onto out. Each sample is the
  // native sample of its latest tick: the native ticks before it run the
  // envelopes, phases, LFOs and modulators (feedback), not the carriers.
  void render(int32_t *out, int n, uint32_t out_rate);

  // host tests: apply a synth register write now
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
    uint32_t phase;      // 10.10, less phase_step * ticks: moves only when the step changes
    uint32_t phase_step; // cached, with the current PM value
    uint16_t env;        // attenuation 0..0x3ff
    uint16_t total_level; // TL << 3 plus key scale level
    uint16_t sustain;
    uint8_t offset;      // register offset: reg 0x20 + offset etc.
    uint8_t state;
    uint8_t key_state;
    uint8_t keyon_live;  // bit 0 channel key, bit 1 rhythm key
    uint8_t multiple;    // x.1
    uint8_t lfo;         // AM and PM enable, reg $20 b7/b6
    uint16_t eg_mask;    // envelope steps where counter & eg_mask == 0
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
  uint32_t ticks; // native ticks run: envelope counter and phase time
  uint32_t noise_lfsr;
  uint16_t lfo_am_counter;
  uint16_t lfo_pm_counter;
  uint8_t lfo_am;
  int8_t lfo_pm;    // PM value the PM operators' phase_step holds
  uint16_t active;  // channel bit set: some operator still sounds
  uint16_t with_feedback; // channel bit set: feedback level not 0
  uint16_t eg_any;  // AND of the eg_mask of the sounding operators
  bool resting;     // every operator released and at full attenuation
  bool modified;    // a register changed since the last prepare()
  uint16_t prepare_count;

  // single producer, single consumer; one slot stays empty. Entry:
  // reg << 8 | value, MARK (reg $00, never a synth write) a writeMark().
  uint16_t ring[RING_SIZE];
  std::atomic<uint16_t> head; // producer
  std::atomic<uint16_t> tail; // consumer
  std::atomic<uint16_t> marks_in; // producer: marks pushed
  uint16_t marks_out;             // consumer: marks applied
  uint16_t dropped_;
  uint32_t tick_frac; // 16.16 native ticks owed to the output
  int16_t last;       // sample held between ticks

  void push(uint16_t entry);
  void drain();
  void tick();
  void advance(uint32_t count);
  void skip(uint32_t count);
  int16_t mix();
  void keyon(uint8_t c, uint8_t ops, uint8_t type);
  uint8_t reg(uint8_t base, const Op &o) const { return regs[base + o.offset]; }
  uint32_t blockFreq(uint8_t c) const;
  void prepare();
  void cacheOp(uint8_t c, Op &o);
  void keystate(Op &o, uint8_t on);
  void settle(Op &o);
  void envelope(Op &o, uint32_t counter);
  void envelopes();
  uint32_t phaseStep(uint8_t c, const Op &o, int32_t pm) const;
  void refreshPm(int32_t pm);
  void setStep(Op &o, uint32_t step) const;
  uint32_t phaseOf(const Op &o) const;
  int32_t volume(const Op &o, uint32_t phase) const;
  int32_t modulator(uint8_t c);
  int32_t output(uint8_t c);
  int32_t rhythm(uint8_t c);
};

#endif
