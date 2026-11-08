#include "ym2203fm.h"
#include "fm_common.h"
#include "../hal/hal_attr.h"

#include <string.h>

// Port of ymfm (https://github.com/aaronsgiles/ymfm), BSD-3-Clause,
// Copyright (c) 2021, Aaron Giles. All rights reserved. Function names in
// the comments refer to ymfm_fm.ipp / ymfm_opn.cpp.

static const uint16_t EG_QUIET = 0x380;
static const uint16_t EG_MAX = 0x3ff;
static const uint16_t PREPARE_PERIOD = 4096; // re-prepare to catch ending notes
static const uint8_t REG_KEY = 0x28;
static const uint8_t REG_MODE = 0x27;
static const uint8_t KEY_CHANNEL_NONE = 3;
static const uint8_t KEYON_NORMAL = 1; // keyon_live bit 0
static const uint16_t MARK = 0x0100;    // ring entry of writeMark()
static const uint16_t MARK_LAG = 12;    // marks queued beyond this: catch up

using fm::INCREMENT_TABLE;
using fm::POWER_TABLE;
using fm::SIN_TABLE;
using fm::bits;
using fm::clampOut;
using fm::effectiveRate;
using fm::roundtripFp;

// detune_adjustment per 5-bit keycode and detune & 3
static const uint8_t HAL_HOT_DATA DETUNE_TABLE[32][4] = {
  { 0,  0,  1,  2 },  { 0,  0,  1,  2 },  { 0,  0,  1,  2 },  { 0,  0,  1,  2 },
  { 0,  1,  2,  2 },  { 0,  1,  2,  3 },  { 0,  1,  2,  3 },  { 0,  1,  2,  3 },
  { 0,  1,  2,  4 },  { 0,  1,  3,  4 },  { 0,  1,  3,  4 },  { 0,  1,  3,  5 },
  { 0,  2,  4,  5 },  { 0,  2,  4,  6 },  { 0,  2,  4,  6 },  { 0,  2,  5,  7 },
  { 0,  2,  5,  8 },  { 0,  3,  6,  8 },  { 0,  3,  6,  9 },  { 0,  3,  7, 10 },
  { 0,  4,  8, 11 },  { 0,  4,  8, 12 },  { 0,  4,  9, 13 },  { 0,  5, 10, 14 },
  { 0,  5, 11, 16 },  { 0,  6, 12, 17 },  { 0,  6, 13, 19 },  { 0,  7, 14, 20 },
  { 0,  8, 16, 22 },  { 0,  8, 16, 22 },  { 0,  8, 16, 22 },  { 0,  8, 16, 22 }
};

// s_algorithm_ops: op2/op3/op4 modulation input (opout index) and which
// of op1..op3 also reach the output
#define ALGORITHM(op2in, op3in, op4in, op1out, op2out, op3out) \
  ((op2in) | ((op3in) << 1) | ((op4in) << 4) | ((op1out) << 7) | ((op2out) << 8) | ((op3out) << 9))
static const uint16_t HAL_HOT_DATA ALGORITHM_OPS[8] = {
  ALGORITHM(1,2,3, 0,0,0), // 0: O1 -> O2 -> O3 -> O4 -> out (O4)
  ALGORITHM(0,5,3, 0,0,0), // 1: (O1 + O2) -> O3 -> O4 -> out (O4)
  ALGORITHM(0,2,6, 0,0,0), // 2: (O1 + (O2 -> O3)) -> O4 -> out (O4)
  ALGORITHM(1,0,7, 0,0,0), // 3: ((O1 -> O2) + O3) -> O4 -> out (O4)
  ALGORITHM(1,0,3, 0,1,0), // 4: ((O1 -> O2) + (O3 -> O4)) -> out (O2+O4)
  ALGORITHM(1,1,1, 0,1,1), // 5: ((O1 -> O2) + (O1 -> O3) + (O1 -> O4)) -> out (O2+O3+O4)
  ALGORITHM(1,0,0, 0,1,1), // 6: ((O1 -> O2) + O3 + O4) -> out (O2+O3+O4)
  ALGORITHM(0,0,0, 1,1,1)  // 7: (O1 + O2 + O3 + O4) -> out (O1+O2+O3+O4)
};
#undef ALGORITHM

// operator register offsets inside a channel: carrier 1, modulator 1,
// carrier 2, modulator 2 (ymfm opn operator_map, bit-swapped)
static const uint8_t HAL_HOT_DATA OP_OFFSET[4] = {0, 8, 4, 12};

void Ym2203Fm::reset() {
  memset(regs, 0, sizeof(regs));
  memset(ch, 0, sizeof(ch));
  for (uint8_t c = 0; c < CHANNELS; c++) {
    for (uint8_t n = 0; n < OPS; n++) {
      Op &o = ch[c].op[n];
      o.offset = c + OP_OFFSET[n];
      o.env = EG_MAX;
      o.state = EG_RELEASE;
    }
  }
  env_counter = 0;
  prescale = 6;
  active = (1 << CHANNELS) - 1;
  modified = true;
  prepare_count = 0;

  head.store(0, std::memory_order_relaxed);
  tail.store(0, std::memory_order_relaxed);
  dropped_ = 0;
  marks_in.store(0, std::memory_order_relaxed);
  marks_out = 0;
  tick_frac = 0;
  last = 0;
}

void HAL_HOT_CODE Ym2203Fm::push(uint16_t entry) {
  const uint16_t h = head.load(std::memory_order_relaxed);
  const uint16_t next = (h + 1) % RING_SIZE;
  if (next == tail.load(std::memory_order_acquire)) {
    dropped_++;
    return;
  }
  ring[h] = entry;
  head.store(next, std::memory_order_release);
}

void HAL_HOT_CODE Ym2203Fm::writeAddress(uint8_t addr) {
  if (addr >= 0x2d && addr <= 0x2f) {
    push((uint16_t)(addr - 0x20) << 8);
  }
}

void HAL_HOT_CODE Ym2203Fm::writeData(uint8_t reg, uint8_t value) {
  if (reg >= 0x10) {
    push((uint16_t)(reg << 8) | value);
  }
}

void HAL_HOT_CODE Ym2203Fm::writeMark() {
  const uint16_t dropped_before = dropped_;
  push(MARK);
  if (dropped_ == dropped_before) {
    marks_in.store(marks_in.load(std::memory_order_relaxed) + 1, std::memory_order_release);
  }
}

// Applies the queued writes, up to and including the next mark unless the
// marks fell behind by more than MARK_LAG. Key writes of one batch were
// milliseconds apart on the sound CPU but land between two FM ticks here;
// prepare() in between keeps a key off + key on pair from collapsing into
// "on".
void HAL_HOT_CODE Ym2203Fm::drain() {
  uint16_t t = tail.load(std::memory_order_relaxed);
  const uint16_t h = head.load(std::memory_order_acquire);
  const uint16_t marks = marks_in.load(std::memory_order_acquire);
  bool key_pending = false;
  for (; t != h; t = (t + 1) % RING_SIZE) {
    if (ring[t] == MARK) {
      marks_out++;
      if ((uint16_t)(marks - marks_out) <= MARK_LAG) {
        t = (t + 1) % RING_SIZE;
        break;
      }
      continue;
    }
    const uint8_t reg = ring[t] >> 8;
    if (reg < 0x10) {
      applyAddress(reg + 0x20);
      continue;
    }
    if (reg == REG_KEY) {
      if (key_pending) {
        prepare();
      }
      key_pending = true;
    }
    applyWrite(reg, ring[t] & 0xff);
  }
  tail.store(t, std::memory_order_release);
}

// FM ticks run at fmRate(); the output takes the latest tick's sample, or
// the mean of the sample's ticks (average_). At out_rate == fmRate() this
// is exactly clock() per sample.
void HAL_HOT_CODE Ym2203Fm::render(int32_t *out, int n, uint32_t out_rate) {
  drain();
  const uint32_t step = (uint32_t)(((uint64_t)fmRate() << 16) / out_rate);
  for (int i = 0; i < n; i++) {
    tick_frac += step;
    const uint32_t ticks = tick_frac >> 16;
    tick_frac &= 0xffff;
    if (ticks && average_) {
      int32_t sum = 0;
      for (uint32_t t = 0; t < ticks; t++) {
        sum += clock();
      }
      last = (int16_t)(sum / (int32_t)ticks);
    } else if (ticks) {
      advance(ticks);
      last = mix();
    }
    out[i] += last;
  }
}

uint32_t Ym2203Fm::fmRate() const {
  return clock_hz / (12 * prescale);
}

// ym2203::write_address: $2D-$2F select the prescaler
void HAL_HOT_CODE Ym2203Fm::applyAddress(uint8_t addr) {
  if (addr == 0x2d) {
    prescale = 6;
  } else if (addr == 0x2e && prescale == 6) {
    prescale = 3;
  } else if (addr == 0x2f) {
    prescale = 2;
  }
}

// fm_engine_base::write + opn_registers_base::write
void HAL_HOT_CODE Ym2203Fm::applyWrite(uint8_t reg, uint8_t value) {
  if (reg < 0x10) {
    return; // SSG
  }
  modified = true;
  if (reg == REG_MODE) {
    regs[reg] = value; // timers and ch3 modes not emulated
    return;
  }

  // $A0-$A6: upper half latches, lower half commits both
  if ((reg & 0xf0) == 0xa0) {
    if (bits(reg, 0, 2) == 3) {
      return;
    }
    const uint8_t latch = 0xb8 | bits(reg, 3, 1);
    if (bits(reg, 2, 1)) {
      regs[latch] = value | 0x80;
    } else if (regs[latch] & 0x80) {
      regs[reg] = value;
      regs[reg | 4] = regs[latch] & 0x3f;
      regs[latch] = 0;
    }
    return;
  }
  if ((reg & 0xf8) == 0xb8) {
    return; // internal latches
  }

  regs[reg] = value;
  if (reg != REG_KEY) {
    return;
  }
  const uint8_t c = bits(value, 0, 2);
  if (c == KEY_CHANNEL_NONE) {
    return;
  }
  for (uint8_t n = 0; n < OPS; n++) {
    Op &o = ch[c].op[n];
    o.keyon_live = (o.keyon_live & ~KEYON_NORMAL) | bits(value, 4 + n, 1);
  }
}

// cache_operator_data + compute_phase_step (no LFO)
void HAL_HOT_CODE Ym2203Fm::cacheOp(uint8_t c, Op &o) {
  const uint32_t block_freq = (bits(regs[0xa4 + c], 0, 6) << 8) | regs[0xa0 + c];

  uint32_t keycode = bits(block_freq, 10, 4) << 1;
  keycode |= bits(0xfe80, bits(block_freq, 7, 4), 1);

  const uint8_t r30 = reg(0x30, o);
  const uint32_t detune = bits(r30, 4, 3);
  int32_t dt = DETUNE_TABLE[keycode][detune & 3];
  if (bits(detune, 2, 1)) {
    dt = -dt;
  }
  uint32_t multiple = bits(r30, 0, 4) * 2;
  if (multiple == 0) {
    multiple = 1;
  }

  const uint32_t fnum = bits(block_freq, 0, 11) << 1;
  const uint32_t block = bits(block_freq, 11, 3);
  uint32_t step = (fnum << block) >> 2;
  step += dt;
  step &= 0x1ffff;
  o.phase_step = (step * multiple) >> 1;

  o.total_level = bits(reg(0x40, o), 0, 7) << 3;

  // 4-bit sustain level, 15 means 31
  uint32_t sl = bits(reg(0x80, o), 4, 4);
  sl |= (sl + 1) & 0x10;
  o.sustain = sl << 5;

  const uint8_t r50 = reg(0x50, o);
  const uint32_t ksr = keycode >> (bits(r50, 6, 2) ^ 3);
  o.rate[EG_ATTACK] = effectiveRate(bits(r50, 0, 5) * 2, ksr);
  o.rate[EG_DECAY] = effectiveRate(bits(reg(0x60, o), 0, 5) * 2, ksr);
  o.rate[EG_SUSTAIN] = effectiveRate(bits(reg(0x70, o), 0, 5) * 2, ksr);
  o.rate[EG_RELEASE] = effectiveRate(bits(reg(0x80, o), 0, 4) * 4 + 2, ksr);
}

// clock_keystate, start_attack, start_release
void HAL_HOT_CODE Ym2203Fm::keystate(Op &o, uint8_t on) {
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
  o.phase = 0;
  if (o.rate[EG_ATTACK] >= 62) {
    o.env = 0;
  }
}

// fm_channel::prepare for all channels: cache registers, apply key changes
void HAL_HOT_CODE Ym2203Fm::prepare() {
  active = 0;
  for (uint8_t c = 0; c < CHANNELS; c++) {
    for (uint8_t n = 0; n < OPS; n++) {
      Op &o = ch[c].op[n];
      cacheOp(c, o);
      keystate(o, o.keyon_live != 0);
      if (o.state != EG_RELEASE || o.env < EG_QUIET) {
        active |= 1 << c;
      }
    }
  }
}

// clock_envelope; counter = env_counter >> 2
void HAL_HOT_CODE Ym2203Fm::envelope(Op &o, uint32_t counter) {
  if (o.state == EG_ATTACK && o.env == 0) {
    o.state = EG_DECAY;
  }
  if (o.state == EG_DECAY && o.env >= o.sustain) {
    o.state = EG_SUSTAIN;
  }

  const uint32_t rate = o.rate[o.state];
  const uint32_t shift = rate >> 2;
  counter <<= shift;
  if (bits(counter, 0, 11) != 0) {
    return;
  }
  const uint32_t index = bits(counter, shift <= 11 ? 11 : shift, 3);
  const uint32_t inc = bits(INCREMENT_TABLE[rate], 4 * index, 4);

  if (o.state == EG_ATTACK) {
    if (rate < 62) {
      o.env += (~o.env * inc) >> 4;
    }
    return;
  }
  o.env += inc;
  if (o.env >= 0x400) {
    o.env = EG_MAX;
  }
}

// compute_volume without AM: 14-bit signed operator output
int32_t Ym2203Fm::volume(const Op &o, uint32_t phase) const {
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
  if (env > EG_MAX) {
    env = EG_MAX;
  }
  const uint32_t att = sin_att + (env << 2);
  const int32_t result = POWER_TABLE[att & 0xff] >> (att >> 8);
  return negative ? -result : result;
}

// fm_channel::output_4op, rshift 0, clipmax 32767
int32_t HAL_HOT_CODE Ym2203Fm::output(Channel &c) {
  const uint8_t b0 = regs[0xb0 + (c.op[0].offset & 3)];
  const uint32_t feedback = bits(b0, 3, 3);
  int32_t opmod = 0;
  if (feedback != 0) {
    opmod = (c.feedback[0] + c.feedback[1]) >> (10 - feedback);
  }

  int16_t opout[8];
  opout[0] = 0;
  opout[1] = c.feedback_in = volume(c.op[0], (c.op[0].phase >> 10) + opmod);

  const uint32_t algo = ALGORITHM_OPS[bits(b0, 0, 3)];
  opmod = opout[bits(algo, 0, 1)] >> 1;
  opout[2] = volume(c.op[1], (c.op[1].phase >> 10) + opmod);
  opout[5] = opout[1] + opout[2];

  opmod = opout[bits(algo, 1, 3)] >> 1;
  opout[3] = volume(c.op[2], (c.op[2].phase >> 10) + opmod);
  opout[6] = opout[1] + opout[3];
  opout[7] = opout[2] + opout[3];

  opmod = opout[bits(algo, 4, 3)] >> 1;
  int32_t result = volume(c.op[3], (c.op[3].phase >> 10) + opmod);

  const int32_t clipmax = 32767;
  const int32_t clipmin = -clipmax - 1;
  if (bits(algo, 7, 1)) {
    result = clampOut(result + opout[1], clipmin, clipmax);
  }
  if (bits(algo, 8, 1)) {
    result = clampOut(result + opout[2], clipmin, clipmax);
  }
  if (bits(algo, 9, 1)) {
    result = clampOut(result + opout[3], clipmin, clipmax);
  }
  return result;
}

// ym2203::clock_fm: engine clock, output of the active channels, DAC
int16_t HAL_HOT_CODE Ym2203Fm::clock() {
  advance(1);
  return mix();
}

// fm_engine_base::clock, ticks times in a row. Only the envelopes need
// every tick; prepare() changes phases only on the first tick (writes are
// applied before render's loop), so phases advance once by ticks steps.
void HAL_HOT_CODE Ym2203Fm::advance(uint32_t ticks) {
  for (uint32_t t = 0; t < ticks; t++) {
    if (modified || prepare_count++ >= PREPARE_PERIOD) {
      prepare();
      modified = false;
      prepare_count = 0;
    }

    // envelope counter x.2, the sub-counter wraps at 3
    if (bits(++env_counter, 0, 2) == 3) {
      env_counter += 1;
    }
    if (bits(env_counter, 0, 2) != 0) {
      continue;
    }
    for (uint8_t c = 0; c < CHANNELS; c++) {
      for (uint8_t n = 0; n < OPS; n++) {
        envelope(ch[c].op[n], env_counter >> 2);
      }
    }
  }

  for (uint8_t c = 0; c < CHANNELS; c++) {
    Channel &chan = ch[c];
    chan.feedback[0] = ticks > 1 ? chan.feedback_in : chan.feedback[1];
    chan.feedback[1] = chan.feedback_in;
    for (uint8_t n = 0; n < OPS; n++) {
      chan.op[n].phase += chan.op[n].phase_step * ticks;
    }
  }
}

// fm_engine_base::output + roundtrip_fp
int16_t HAL_HOT_CODE Ym2203Fm::mix() {
  int32_t sum = 0;
  for (uint8_t c = 0; c < CHANNELS; c++) {
    if (active & (1 << c)) {
      sum += output(ch[c]);
    }
  }
  return roundtripFp(sum);
}
