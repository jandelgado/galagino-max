#include "ym3526fm.h"
#include "../hal/hal_attr.h"
#include "fm_common.h"

#include <string.h>

// Port of ymfm (https://github.com/aaronsgiles/ymfm), BSD-3-Clause,
// Copyright (c) 2021, Aaron Giles. All rights reserved. Function names in
// the comments refer to ymfm_fm.ipp / ymfm_opl.cpp.

using fm::INCREMENT_TABLE;
using fm::POWER_TABLE;
using fm::SIN_TABLE;
using fm::bits;
using fm::clampOut;
using fm::effectiveRate;
using fm::roundtripFp;

static const uint16_t EG_QUIET = 0x380;
static const uint16_t EG_MAX = 0x3ff;
static const uint16_t PREPARE_PERIOD = 4096; // re-prepare to catch ending notes
static const uint16_t EG_MASK_NONE = 0x7ff;  // eg_any with no sounding operator
static const int32_t CLIP_MAX = 32767;
static const int32_t CLIP_MIN = -CLIP_MAX - 1;
static const uint16_t MARK = 0x0000;  // ring entry of writeMark()
static const uint16_t MARK_LAG = 12;  // marks queued beyond this: catch up
static const uint16_t KEY_RHYTHM_BIT = 1 << 9; // drain(): $BD next to the 9 channel bits

static const uint8_t REG_NOTE_SELECT = 0x08;
static const uint8_t REG_FIRST_OP = 0x20;
static const uint8_t REG_FNUM = 0xa0;
static const uint8_t REG_KEY_BLOCK = 0xb0;
static const uint8_t REG_RHYTHM = 0xbd;
static const uint8_t REG_FB_CONN = 0xc0;

// keyon_live bits (ymfm keyon_type)
static const uint8_t KEYON_NORMAL = 0;
static const uint8_t KEYON_RHYTHM = 1;

// LFOs: AM triangle of 210 * 64 steps, PM in 8 chunks of 1024 steps
static const uint16_t AM_PERIOD = 210 * 64;
static const uint16_t AM_HALF = 105 * 64;
static const uint16_t PM_CHUNK = 1024;
static const int8_t HAL_HOT_DATA PM_SCALE[8] = {8, 4, 0, -4, -8, -4, 0, 4};
static const uint8_t LFO_AM = 0x80; // reg $20 bits
static const uint8_t LFO_PM = 0x40;

// rhythm channels: 6 bass drum, 7 high hat + snare, 8 tom + top cymbal
static const uint8_t CH_BD = 6;
static const uint8_t CH_HH_SD = 7;
static const uint8_t CH_TOM_TC = 8;
static const uint8_t OP_HH = 2 * 7;     // phase select source (channel 7, operator 1)
static const uint8_t OP_TC = 2 * 8 + 1; // phase select source (channel 8, operator 2)

// opl_key_scale_atten: top 4 bits of FNUM at block 7, 0.75 dB units
static const uint8_t HAL_HOT_DATA KSL_TABLE[16] = {0,  24, 32, 37, 40, 43, 45, 47,
                                                   48, 50, 51, 52, 53, 54, 55, 56};

// op[] is channel major: op[2 * c + n], n 0 = modulator, 1 = carrier
static inline uint8_t opIndex(uint8_t c, uint8_t n) {
  return 2 * c + n;
}

// ymfm operator number of op[i] (operator_map), it gives the register offset
static uint8_t chipOperator(uint8_t i) {
  const uint8_t c = i >> 1;
  return (c % 3) + 6 * (c / 3) + 3 * (i & 1);
}

// PM LFO value of one LFO step (opl_clock_noise_and_lfo)
static inline int32_t pmValue(uint16_t counter, uint32_t depth) {
  return PM_SCALE[bits(counter, 10, 3)] >> (depth ^ 1);
}

void Ym3526Fm::reset() {
  memset(regs, 0, sizeof(regs));
  memset(op, 0, sizeof(op));
  memset(ch, 0, sizeof(ch));
  for (uint8_t n = 0; n < OPS; n++) {
    const uint8_t chip_op = chipOperator(n);
    op[n].offset = chip_op + 2 * (chip_op / 6);
    op[n].env = EG_MAX;
    op[n].state = EG_RELEASE;
  }
  ticks = 0;
  noise_lfsr = 1;
  lfo_am_counter = 0;
  lfo_pm_counter = 0;
  lfo_am = 0;
  lfo_pm = 0;
  active = (1 << CHANNELS) - 1;
  with_feedback = 0;
  eg_any = 0;
  resting = false;
  modified = true;
  prepare_count = 0;

  head.store(0, std::memory_order_relaxed);
  tail.store(0, std::memory_order_relaxed);
  marks_in.store(0, std::memory_order_relaxed);
  marks_out = 0;
  dropped_ = 0;
  tick_frac = 0;
  last = 0;
}

void YM3526_HOT Ym3526Fm::push(uint16_t entry) {
  const uint16_t h = head.load(std::memory_order_relaxed);
  const uint16_t next = (h + 1) % RING_SIZE;
  if (next == tail.load(std::memory_order_acquire)) {
    dropped_++;
    return;
  }
  ring[h] = entry;
  head.store(next, std::memory_order_release);
}

void YM3526_HOT Ym3526Fm::writeData(uint8_t reg, uint8_t value) {
  if (reg == REG_NOTE_SELECT || reg >= REG_FIRST_OP) {
    push((uint16_t)(reg << 8) | value);
  }
}

void YM3526_HOT Ym3526Fm::writeMark() {
  const uint16_t dropped_before = dropped_;
  push(MARK);
  if (dropped_ == dropped_before) {
    marks_in.store(marks_in.load(std::memory_order_relaxed) + 1, std::memory_order_release);
  }
}

// Applies the queued writes, up to and including the next mark unless the
// marks fell behind by more than MARK_LAG. Key writes of one batch were
// milliseconds apart on the sound CPU but land between two ticks here: a
// second key write to the same channel runs prepare() first, so a key off +
// key on pair retriggers instead of collapsing into "on".
void YM3526_HOT Ym3526Fm::drain() {
  uint16_t t = tail.load(std::memory_order_relaxed);
  const uint16_t h = head.load(std::memory_order_acquire);
  const uint16_t marks = marks_in.load(std::memory_order_acquire);
  uint16_t keys = 0; // key registers written in this batch
  for (; t != h; t = (t + 1) % RING_SIZE) {
    if (ring[t] == MARK) {
      marks_out++;
      // signed: writeMark() queues the mark before it counts it, so a mark
      // seen early gives -1, which must stop here too
      if ((int16_t)(marks - marks_out) <= MARK_LAG) {
        t = (t + 1) % RING_SIZE;
        break;
      }
      continue;
    }

    const uint8_t reg = ring[t] >> 8;
    const uint8_t c = reg - REG_KEY_BLOCK;
    const uint16_t key = reg == REG_RHYTHM ? KEY_RHYTHM_BIT : (c < CHANNELS ? 1 << c : 0);
    if (keys & key) {
      prepare();
      keys = 0;
    }
    keys |= key;
    applyWrite(reg, ring[t] & 0xff);
  }
  tail.store(t, std::memory_order_release);
}

// native ticks per output sample in 16.16; at out_rate == fmRate() this is
// exactly clock() per sample
void YM3526_HOT Ym3526Fm::render(int32_t *out, int n, uint32_t out_rate) {
  drain();
  const uint32_t step = (uint32_t)(((uint64_t)fmRate() << 16) / out_rate);

  // silent chip (most of an attract mode): all ticks of the call at once
  if (resting && !active && !modified) {
    const uint64_t total = tick_frac + (uint64_t)step * n;
    tick_frac = total & 0xffff;
    skip((uint32_t)(total >> 16));
    for (int i = 0; i < n; i++) {
      out[i] += last;
    }
    return;
  }

  for (int i = 0; i < n; i++) {
    tick_frac += step;
    const uint32_t count = tick_frac >> 16;
    tick_frac &= 0xffff;
    if (count) {
      advance(count);
      last = mix();
    }
    out[i] += last;
  }
}

// fm_channel::keyonoff for both operators of a channel
void YM3526_HOT Ym3526Fm::keyon(uint8_t c, uint8_t ops, uint8_t type) {
  for (uint8_t n = 0; n < 2; n++) {
    Op &o = op[opIndex(c, n)];
    o.keyon_live = (o.keyon_live & ~(1 << type)) | (bits(ops, n, 1) << type);
  }
}

// fm_engine_base::write + opl_registers_base::write
void YM3526_HOT Ym3526Fm::applyWrite(uint8_t reg, uint8_t value) {
  regs[reg] = value;
  modified = true;

  // rhythm keys: BD both operators, HH + SD, TOM + TC; all off without rhythm mode
  if (reg == REG_RHYTHM) {
    const uint8_t keys = bits(value, 5, 1) ? bits(value, 0, 5) : 0;
    keyon(CH_BD, bits(keys, 4, 1) ? 3 : 0, KEYON_RHYTHM);
    keyon(CH_HH_SD, bits(keys, 0, 1) | (bits(keys, 3, 1) << 1), KEYON_RHYTHM);
    keyon(CH_TOM_TC, bits(keys, 2, 1) | (bits(keys, 1, 1) << 1), KEYON_RHYTHM);
    return;
  }

  const uint8_t f = reg - REG_FB_CONN;
  if (f < CHANNELS) {
    with_feedback = (with_feedback & ~(1 << f)) | ((bits(value, 1, 3) != 0) << f);
    return;
  }

  const uint8_t c = reg - REG_KEY_BLOCK;
  if (c < CHANNELS) {
    keyon(c, bits(value, 5, 1) ? 3 : 0, KEYON_NORMAL);
  }
}

uint32_t Ym3526Fm::blockFreq(uint8_t c) const {
  return (bits(regs[REG_KEY_BLOCK + c], 0, 5) << 8) | regs[REG_FNUM + c];
}

// opl_compute_phase_step: 10-bit FNUM as a 12-bit fraction, PM by its top 3 bits
uint32_t YM3526_HOT Ym3526Fm::phaseStep(uint8_t c, const Op &o, int32_t pm) const {
  const uint32_t block_freq = blockFreq(c);
  uint32_t fnum = bits(block_freq, 0, 10) << 2;
  fnum += ((uint32_t)pm * bits(block_freq, 7, 3)) >> 1;
  fnum &= 0xfff;
  const uint32_t step = (fnum << bits(block_freq, 10, 3)) >> 2;
  return (step * o.multiple) >> 1;
}

// new step from the current tick on, the phase itself stays
inline __attribute__((always_inline)) void Ym3526Fm::setStep(Op &o, uint32_t step) const {
  o.phase += (o.phase_step - step) * ticks;
  o.phase_step = step;
}

// 10-bit phase (bits above it: not masked) at the current tick
inline __attribute__((always_inline)) uint32_t Ym3526Fm::phaseOf(const Op &o) const {
  return (o.phase + o.phase_step * ticks) >> 10;
}

// opl_registers_base::cache_operator_data
void YM3526_HOT Ym3526Fm::cacheOp(uint8_t c, Op &o) {
  const uint32_t block_freq = blockFreq(c);
  const uint32_t block = bits(block_freq, 10, 3);

  // keycode: block plus FNUM bit 9 or 8 by the note select
  const uint32_t note_select = bits(regs[REG_NOTE_SELECT], 6, 1);
  const uint32_t keycode = (block << 1) | bits(block_freq, 9 - note_select, 1);

  // multiple 0..15 as x.1: 0.5,1,2,..,10,10,12,12,15,15
  const uint8_t r20 = reg(0x20, o);
  const uint32_t m = bits(r20, 0, 4);
  o.multiple = ((m & 0xe) | bits(0xc2aa, m, 1)) * 2;
  if (o.multiple == 0) {
    o.multiple = 1;
  }
  o.lfo = r20 & (LFO_AM | LFO_PM);
  setStep(o, phaseStep(c, o, (o.lfo & LFO_PM) ? lfo_pm : 0));

  // total level plus key scale level (KSL bits swapped: 1.5, 3, 6 dB/oct)
  const uint8_t r40 = reg(0x40, o);
  o.total_level = bits(r40, 0, 6) << 3;
  const uint32_t ksl = bits(r40, 7, 1) | (bits(r40, 6, 1) << 1);
  if (ksl != 0) {
    const int32_t atten = KSL_TABLE[bits(block_freq, 6, 4)] - 8 * (int32_t)(block ^ 7);
    o.total_level += (atten < 0 ? 0 : atten) << ksl;
  }

  // 4-bit sustain level, 15 means 31
  const uint8_t r80 = reg(0x80, o);
  uint32_t sl = bits(r80, 4, 4);
  sl |= (sl + 1) & 0x10;
  o.sustain = sl << 5;

  // rates; EG type 1 holds the sustain, 0 releases from it
  const uint8_t r60 = reg(0x60, o);
  const uint32_t ksr = keycode >> (2 * (bits(r20, 4, 1) ^ 1));
  const uint32_t release = effectiveRate(bits(r80, 0, 4) * 4, ksr);
  o.rate[EG_ATTACK] = effectiveRate(bits(r60, 4, 4) * 4, ksr);
  o.rate[EG_DECAY] = effectiveRate(bits(r60, 0, 4) * 4, ksr);
  o.rate[EG_SUSTAIN] = bits(r20, 5, 1) ? 0 : release;
  o.rate[EG_RELEASE] = release;
}

// clock_keystate, start_attack, start_release
void YM3526_HOT Ym3526Fm::keystate(Op &o, uint8_t on) {
  if (on == o.key_state) {
    return;
  }
  o.key_state = on;
  if (!on) {
    if (o.state < EG_RELEASE) {
      o.state = EG_RELEASE;
    }
    return;
  }
  if (o.state == EG_ATTACK) {
    return;
  }
  o.state = EG_ATTACK;
  o.phase = 0 - o.phase_step * ticks; // phase 0 now
  if (o.rate[EG_ATTACK] >= 62) {
    o.env = 0;
  }
}

// fm_channel::prepare for all channels: cache registers, apply key changes
void YM3526_HOT Ym3526Fm::prepare() {
  active = 0;
  eg_any = EG_MASK_NONE;
  resting = true;
  for (uint8_t c = 0; c < CHANNELS; c++) {
    for (uint8_t n = 0; n < 2; n++) {
      Op &o = op[opIndex(c, n)];
      cacheOp(c, o);
      keystate(o, o.keyon_live != 0);
      settle(o);
      if (o.state != EG_RELEASE || o.env != EG_MAX) {
        eg_any &= o.eg_mask;
        resting = false;
      }
      if (o.state != EG_RELEASE || o.env < EG_QUIET) {
        active |= 1 << c;
      }
    }
  }
}

// state changes at the start of clock_envelope: attack ends at 0, decay at
// the sustain level. They depend on state, env, sustain and rates only, so
// they run after each change of those instead of every tick: after
// prepare() and after an envelope step. Caches the step mask of the rate.
inline __attribute__((always_inline)) void Ym3526Fm::settle(Op &o) {
  if (o.state == EG_ATTACK && o.env == 0) {
    o.state = EG_DECAY;
  }
  if (o.state == EG_DECAY && o.env >= o.sustain) {
    o.state = EG_SUSTAIN;
  }
  // (counter << shift) & 0x7ff == 0 as counter & mask == 0; shift <= 15
  o.eg_mask = 0x7ffu >> (o.rate[o.state] >> 2);
}

// clock_envelope at envelope counter `counter`, settled state
inline __attribute__((always_inline)) void Ym3526Fm::envelope(Op &o, uint32_t counter) {
  if (counter & o.eg_mask) {
    return;
  }
  const uint32_t rate = o.rate[o.state];
  const uint32_t shift = rate >> 2;
  counter <<= shift;
  const uint32_t index = bits(counter, shift <= 11 ? 11 : shift, 3);
  const uint32_t inc = bits(INCREMENT_TABLE[rate], 4 * index, 4);

  if (o.state == EG_ATTACK) {
    if (rate < 62) {
      o.env += (~o.env * inc) >> 4;
    }
  } else {
    o.env += inc;
    if (o.env >= 0x400) {
      o.env = EG_MAX;
    }
  }
  settle(o);
}

// compute_volume: 14-bit signed operator output, AM from the LFO
inline __attribute__((always_inline)) int32_t Ym3526Fm::volume(const Op &o,
                                                               uint32_t phase) const {
  if (o.env > EG_QUIET) {
    return 0;
  }

  // sine attenuation, mirrored in the second quarter, negative in the second half
  uint32_t in = phase & 0x3ff;
  const bool negative = bits(in, 9, 1);
  if (bits(in, 8, 1)) {
    in = ~in;
  }
  const uint32_t sin_att = SIN_TABLE[in & 0xff];

  uint32_t env = o.env + o.total_level;
  if (o.lfo & LFO_AM) {
    env += lfo_am;
  }
  if (env > EG_MAX) {
    env = EG_MAX;
  }
  const uint32_t att = sin_att + (env << 2);
  const int32_t result = POWER_TABLE[att & 0xff] >> (att >> 8);
  return negative ? -result : result;
}

// operator 1 of a channel with self-feedback (fm_channel::output_2op);
// its output is the feedback and the carrier's modulation of the next tick
inline __attribute__((always_inline)) int32_t Ym3526Fm::modulator(uint8_t c) {
  Channel &chan = ch[c];
  const Op &mod = op[opIndex(c, 0)];
  const uint32_t feedback = bits(regs[REG_FB_CONN + c], 1, 3);
  int32_t opmod = 0;
  if (feedback != 0) {
    opmod = (chan.feedback[0] + chan.feedback[1]) >> (10 - feedback);
  }
  chan.feedback_in = volume(mod, phaseOf(mod) + opmod);
  return chan.feedback_in;
}

// fm_channel::output_2op, rshift 1; the carrier is modulated by the
// modulator's previous output (MODULATOR_DELAY)
inline __attribute__((always_inline)) int32_t Ym3526Fm::output(uint8_t c) {
  modulator(c);
  const Channel &chan = ch[c];
  const Op &car = op[opIndex(c, 1)];

  // connection 0: modulator -> carrier; 1: modulator + carrier
  if (!bits(regs[REG_FB_CONN + c], 0, 1)) {
    return volume(car, phaseOf(car) + (chan.feedback[1] >> 1)) >> 1;
  }
  const int32_t result = (chan.feedback[1] >> 1) + (volume(car, phaseOf(car)) >> 1);
  return clampOut(result, CLIP_MIN, CLIP_MAX);
}

// output_rhythm_ch6/7/8: bass drum, high hat + snare, tom + top cymbal
int32_t YM3526_HOT Ym3526Fm::rhythm(uint8_t c) {
  const Op &op1 = op[opIndex(c, 0)];
  const Op &op2 = op[opIndex(c, 1)];

  // bass drum: a 2-operator channel, connection 1 drops the modulator
  if (c == CH_BD) {
    const int32_t out1 = modulator(c);
    const int32_t opmod = bits(regs[REG_FB_CONN + c], 0, 1) ? 0 : out1 >> 1;
    return (volume(op2, phaseOf(op2) + opmod) >> 1) * 2;
  }

  // phase select from the high hat and top cymbal operator phases
  const uint32_t p13 = phaseOf(op[OP_HH]);
  const uint32_t p17 = phaseOf(op[OP_TC]);
  const uint32_t select = (bits(p13, 2, 1) ^ bits(p13, 7, 1)) | bits(p13, 3, 1) |
                          (bits(p17, 5, 1) ^ bits(p17, 3, 1));

  int32_t result;
  if (c == CH_HH_SD) {
    const uint32_t noise = bits(noise_lfsr, 23, 1);
    const uint32_t hh = (select << 9) | (0xd0 >> (2 * (noise ^ select)));
    const uint32_t sd = (0x100 << bits(p13, 8, 1)) ^ (noise << 8);
    result = (volume(op1, hh) >> 1) + (volume(op2, sd) >> 1);
  } else {
    result = (volume(op1, phaseOf(op1)) >> 1) + (volume(op2, 0x100 | (select << 9)) >> 1);
  }
  return clampOut(result, CLIP_MIN, CLIP_MAX) * 2;
}

// ym3526::generate: engine clock, output of the active channels, DAC
int16_t YM3526_HOT Ym3526Fm::clock() {
  advance(1);
  return mix();
}

// new PM value: steps of the operators that follow it
void YM3526_HOT Ym3526Fm::refreshPm(int32_t pm) {
  lfo_pm = pm;
  for (uint8_t i = 0; i < OPS; i++) {
    Op &o = op[i];
    if (o.lfo & LFO_PM) {
      setStep(o, phaseStep(i >> 1, o, pm));
    }
  }
}

// fm_engine_base::clock for one native tick: prepare after writes,
// envelope counter, noise and LFOs, envelopes and phases
void YM3526_HOT Ym3526Fm::tick() {
  if (modified) {
    prepare();
    modified = false;
    prepare_count = 0;
  } else if (prepare_count++ >= PREPARE_PERIOD) {
    prepare();
    prepare_count = 0;
  }

  noise_lfsr <<= 1;
  noise_lfsr |= bits(noise_lfsr, 23, 1) ^ bits(noise_lfsr, 9, 1) ^ bits(noise_lfsr, 8, 1) ^
                bits(noise_lfsr, 1, 1);

  // AM LFO: triangle; depth 0: / 2, 1: x 2
  const uint32_t am = lfo_am_counter++;
  if (am >= AM_PERIOD - 1) {
    lfo_am_counter = 0;
  }
  const uint32_t am_shift = 9 - 2 * bits(regs[REG_RHYTHM], 7, 1);
  lfo_am = (am < AM_HALF ? am : (AM_PERIOD + 63 - am)) >> am_shift;
  // PM changes every 1024 ticks: refresh the PM operators' steps then
  const int32_t pm = pmValue(lfo_pm_counter++, bits(regs[REG_RHYTHM], 6, 1));
  if (pm != lfo_pm) {
    refreshPm(pm);
  }

#pragma GCC unroll 9
  for (uint8_t c = 0; c < CHANNELS; c++) {
    Channel &chan = ch[c];
    chan.feedback[0] = chan.feedback[1];
    chan.feedback[1] = chan.feedback_in;
  }

  // every phase advances with it, silent ones too: in rhythm mode HH and TC
  // read the phase of other operators
  ticks++;
  // most ticks step no envelope: eg_mask of every rate is 2^k - 1, so the
  // AND of all masks is the smallest, and no operator steps while it hits
  if (!(ticks & eg_any)) {
    envelopes();
  }
}

// envelope step of every sounding operator, eg_any of the new rates
void YM3526_HOT Ym3526Fm::envelopes() {
  uint16_t any = EG_MASK_NONE;
  bool rest = true;
  for (uint8_t i = 0; i < OPS; i++) {
    Op &o = op[i];
    if (o.state == EG_RELEASE && o.env == EG_MAX) {
      continue;
    }
    envelope(o, ticks);
    any &= o.eg_mask;
    rest = false;
  }
  eg_any = any;
  resting = rest;
}

// `count` tick() calls of a resting chip without pending writes, same state
// after: no envelope steps and prepare() changes nothing, so only the
// counters, the noise, the LFOs and the phases move. Silent phases count:
// a key on resets its own operators only, and rhythm mode reads the HH and
// TC phases.
void YM3526_HOT Ym3526Fm::skip(uint32_t count) {
  if (!count) {
    return;
  }
  eg_any = EG_MASK_NONE; // what the next envelopes() call would set
  prepare_count = (prepare_count + count) % (PREPARE_PERIOD + 1);

  for (uint32_t t = 0; t < count; t++) {
    noise_lfsr <<= 1;
    noise_lfsr |= bits(noise_lfsr, 23, 1) ^ bits(noise_lfsr, 9, 1) ^ bits(noise_lfsr, 8, 1) ^
                  bits(noise_lfsr, 1, 1);
  }

  // AM: value of the last tick
  const uint32_t am = (lfo_am_counter + count - 1) % AM_PERIOD;
  lfo_am_counter = (am + 1) % AM_PERIOD;
  const uint32_t am_shift = 9 - 2 * bits(regs[REG_RHYTHM], 7, 1);
  lfo_am = (am < AM_HALF ? am : (AM_PERIOD + 63 - am)) >> am_shift;

  // the modulators do not run: their last output moves through the history
  for (uint8_t c = 0; c < CHANNELS; c++) {
    Channel &chan = ch[c];
    chan.feedback[0] = count > 1 ? chan.feedback_in : chan.feedback[1];
    chan.feedback[1] = chan.feedback_in;
  }

  // phases: one stretch per PM chunk, PM is constant inside
  const uint32_t depth = bits(regs[REG_RHYTHM], 6, 1);
  while (count) {
    const uint32_t left = PM_CHUNK - (lfo_pm_counter % PM_CHUNK);
    const uint32_t run = count < left ? count : left;
    const int32_t pm = pmValue(lfo_pm_counter, depth);
    if (pm != lfo_pm) {
      refreshPm(pm);
    }
    ticks += run;
    lfo_pm_counter += run;
    count -= run;
  }
}

// count native ticks; mix() after the last tick gives exactly the native
// sample of that tick. Carriers feed nothing back. A modulator output is
// read by its own feedback on the next two ticks and by the carrier on the
// next tick: ticks before the last run the modulators with feedback, the
// others only on the tick before the last (mix() runs all on the last).
void YM3526_HOT Ym3526Fm::advance(uint32_t count) {
  const bool rhythm_mode = bits(regs[REG_RHYTHM], 5, 1);
  for (uint32_t t = 1; t < count; t++) {
    tick();
    uint16_t run = t == count - 1 ? active : (active & with_feedback);
    if (rhythm_mode) {
      run &= (1 << (CH_BD + 1)) - 1;
    }
    for (uint8_t c = 0; run; c++, run >>= 1) {
      if (run & 1) {
        modulator(c);
      }
    }
  }
  tick();
}

// fm_engine_base::output + roundtrip_fp
int16_t YM3526_HOT Ym3526Fm::mix() {
  const bool rhythm_mode = bits(regs[REG_RHYTHM], 5, 1);
  int32_t sum = 0;
  for (uint8_t c = 0; c < CHANNELS; c++) {
    if (!(active & (1 << c))) {
      continue;
    }
    sum += rhythm_mode && c >= CH_BD ? rhythm(c) : output(c);
  }
  return roundtripFp(sum);
}
