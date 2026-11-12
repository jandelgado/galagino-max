#include <stdio.h>
#include <string.h>
#include <time.h>
#include <unity.h>

#include "../../src/emulation/fm_common.cpp"
#include "../../src/emulation/ym2203fm.h" // .cpp: deps_ym2203fm.cpp
#include "../../src/emulation/ym3526fm.cpp"
#include "../test_ym2203fm/ym_trace_1943.h"
#include "ym3526_rhythm_ref.h"
// MAME write traces, local only (.gitignore)
#if __has_include("ym3526_trace_athena.h") && __has_include("ym3526_trace_ikari.h")
#define HAVE_TRACES 1
#include "ym3526_trace_athena.h"
#include "ym3526_trace_ikari.h"
#endif

void setUp(void) {}
void tearDown(void) {}

static const uint32_t HEAD_LEN = 4096;

static uint32_t crc32_update(uint32_t crc, const uint8_t *p, size_t n) {
  crc = ~crc;
  while (n--) {
    crc ^= *p++;
    for (int k = 0; k < 8; k++) {
      crc = (crc >> 1) ^ (0xEDB88320u & (0u - (crc & 1)));
    }
  }
  return ~crc;
}

struct Fixture {
  const char *name;
  const Ym3526TraceWrite *trace;
  size_t writes;
  uint32_t ticks;
  const uint32_t *head_start;
  const int16_t (*head)[HEAD_LEN];
  const uint32_t *crc;
};

#define FIXTURE(P, NAME)                                                                       \
  {NAME, P##_TRACE, sizeof(P##_TRACE) / sizeof(P##_TRACE[0]), P##_TICKS, P##_HEAD_START,     \
   P##_HEAD, P##_CRC}

#ifdef HAVE_TRACES
static const Fixture IKARI = FIXTURE(YM3526_IKARI, "ikari");
static const Fixture ATHENA = FIXTURE(YM3526_ATHENA, "athena");
#endif  // HAVE_TRACES
static const Fixture RHYTHM = FIXTURE(YM3526_RHYTHM, "rhythm");

static Ym3526Fm ym;

// replays a fixture tick by tick: every native sample must equal ymfm's
// (head samples one by one, then the CRC of the whole stream)
static void replay(const Fixture &f, uint8_t chip) {
  ym.reset();
  size_t w = 0;
  uint32_t crc = 0;
  for (uint32_t t = 0; t < f.ticks; t++) {
    for (; w < f.writes && f.trace[w].tick <= t; w++) {
      if (f.trace[w].chip == chip) {
        ym.applyWrite(f.trace[w].reg, f.trace[w].value);
      }
    }

    const int16_t s = ym.clock();
    const uint32_t h = t - f.head_start[chip];
    if (t >= f.head_start[chip] && h < HEAD_LEN && s != f.head[chip][h]) {
      char msg[96];
      snprintf(msg, sizeof(msg), "%s chip %u head sample %u: got %d, ymfm %d", f.name, chip,
               (unsigned)h, s, f.head[chip][h]);
      TEST_FAIL_MESSAGE(msg);
    }
    const uint8_t le[2] = {(uint8_t)s, (uint8_t)((uint16_t)s >> 8)};
    crc = crc32_update(crc, le, 2);
  }
  TEST_ASSERT_EQUAL_HEX32(f.crc[chip], crc);
}

#ifdef HAVE_TRACES
void test_ikari_chip0_matches_ymfm(void) { replay(IKARI, 0); }
void test_ikari_chip1_matches_ymfm(void) { replay(IKARI, 1); }
void test_athena_chip0_matches_ymfm(void) { replay(ATHENA, 0); }
void test_athena_chip1_matches_ymfm(void) { replay(ATHENA, 1); }
#endif  // HAVE_TRACES

// rhythm on (all five drums), keys off, rhythm off: ch 7 returns to its
// melodic note, ch 6 keys on melodic afterwards
void test_rhythm_toggle(void) { replay(RHYTHM, 0); }

void test_fm_rate(void) {
  TEST_ASSERT_EQUAL_UINT32(55555, Ym3526Fm(4000000).fmRate());
  TEST_ASSERT_EQUAL_UINT32(41666, Ym3526Fm(3000000).fmRate());
}

// a note on channel 0 whose modulator never attacks (AR 0): the output is
// the carrier alone, so render() at 24 kHz must equal the native sample of
// its latest tick. ADSR: AR 12, DR 5, SL 4, RR 6, percussive (EG type 0)
static const uint8_t NOTE_PATCH[][2] = {{0x20, 0x01}, {0x23, 0x01}, {0x40, 0x00}, {0x43, 0x00},
                                        {0x60, 0x00}, {0x63, 0xc5}, {0x80, 0x00}, {0x83, 0x46},
                                        {0xc0, 0x00}, {0xa0, 0x44}};
static const uint8_t KEY_ON_CH0[2] = {0xb0, 0x31};
static const uint8_t KEY_OFF_CH0[2] = {0xb0, 0x11};
static const uint32_t OUT_RATE = 24000;

static int32_t out[OUT_RATE];

static void queue(Ym3526Fm &y, const uint8_t (*w)[2], size_t n) {
  for (size_t i = 0; i < n; i++) {
    y.writeData(w[i][0], w[i][1]);
  }
}

static void apply(Ym3526Fm &y, const uint8_t (*w)[2], size_t n) {
  for (size_t i = 0; i < n; i++) {
    y.applyWrite(w[i][0], w[i][1]);
  }
}

static int32_t peak(const int32_t *s, int n) {
  int32_t p = 0;
  for (int i = 0; i < n; i++) {
    const int32_t a = s[i] < 0 ? -s[i] : s[i];
    p = a > p ? a : p;
  }
  return p;
}

// native ticks of each output sample, as render() counts them
struct TickClock {
  uint32_t step;
  uint32_t frac;
  TickClock(uint32_t fm_rate, uint32_t out_rate)
    : step((uint32_t)(((uint64_t)fm_rate << 16) / out_rate)), frac(0) {}
  uint32_t next() {
    frac += step;
    const uint32_t ticks = frac >> 16;
    frac &= 0xffff;
    return ticks;
  }
};

// b steps tick by tick; returns its sample at the latest tick of n output samples
static int16_t latest(Ym3526Fm &b, TickClock &tc) {
  int16_t s = 0;
  for (uint32_t t = tc.next(); t > 0; t--) {
    s = b.clock();
  }
  return s;
}

#ifdef HAVE_TRACES
// render at the native rate equals clock() sample for sample (ikari head)
void test_render_native_equals_clock(void) {
  static Ym3526Fm a, b;
  a.reset();
  b.reset();
  size_t w = 0;
  for (uint32_t t = 0; t < 20000; t++) {
    for (; w < IKARI.writes && IKARI.trace[w].tick <= t; w++) {
      if (IKARI.trace[w].chip == 0) {
        a.writeData(IKARI.trace[w].reg, IKARI.trace[w].value);
        b.applyWrite(IKARI.trace[w].reg, IKARI.trace[w].value);
      }
    }
    int32_t s = 0;
    a.render(&s, 1, a.fmRate());
    TEST_ASSERT_EQUAL_INT32(b.clock(), s);
  }
}
#endif  // HAVE_TRACES

// carrier only, with AM and PM at full depth: render() at 24 kHz takes the
// latest tick's sample (phase, envelope and LFOs advanced by whole ticks)
void test_render_24k_no_feedback_follows_latest_tick(void) {
  static Ym3526Fm a, b;
  static const uint8_t LFO[][2] = {{0xbd, 0xc0}, {0x23, 0xc1}};
  a.reset();
  b.reset();
  queue(a, NOTE_PATCH, sizeof(NOTE_PATCH) / 2);
  queue(a, LFO, 2);
  a.writeData(KEY_ON_CH0[0], KEY_ON_CH0[1]);
  apply(b, NOTE_PATCH, sizeof(NOTE_PATCH) / 2);
  apply(b, LFO, 2);
  b.applyWrite(KEY_ON_CH0[0], KEY_ON_CH0[1]);

  memset(out, 0, sizeof(out));
  a.render(out, OUT_RATE, OUT_RATE);
  TickClock tc(b.fmRate(), OUT_RATE);
  for (uint32_t i = 0; i < OUT_RATE; i++) {
    TEST_ASSERT_EQUAL_INT32(latest(b, tc), out[i]);
  }
  TEST_ASSERT_GREATER_THAN_INT32(1000, peak(out, OUT_RATE));
}

// attack, decay, release after a key off between two render() calls: every
// sample equals the native one, so the envelopes step at the native ticks
void test_render_24k_envelope_exact(void) {
  static Ym3526Fm a, b;
  static const uint32_t KEY_OFF_AT = 7200;
  a.reset();
  b.reset();
  queue(a, NOTE_PATCH, sizeof(NOTE_PATCH) / 2);
  a.writeData(KEY_ON_CH0[0], KEY_ON_CH0[1]);
  apply(b, NOTE_PATCH, sizeof(NOTE_PATCH) / 2);
  b.applyWrite(KEY_ON_CH0[0], KEY_ON_CH0[1]);

  memset(out, 0, sizeof(out));
  a.render(out, KEY_OFF_AT, OUT_RATE);
  a.writeData(KEY_OFF_CH0[0], KEY_OFF_CH0[1]);
  a.render(out + KEY_OFF_AT, OUT_RATE - KEY_OFF_AT, OUT_RATE);
  TickClock tc(b.fmRate(), OUT_RATE);
  for (uint32_t i = 0; i < OUT_RATE; i++) {
    if (i == KEY_OFF_AT) {
      b.applyWrite(KEY_OFF_CH0[0], KEY_OFF_CH0[1]);
    }
    TEST_ASSERT_EQUAL_INT32(latest(b, tc), out[i]);
  }
  TEST_ASSERT_GREATER_THAN_INT32(1000, peak(out, KEY_OFF_AT));
  TEST_ASSERT_EQUAL_INT32(0, peak(out + OUT_RATE - 64, 64));
}

#ifdef HAVE_TRACES
// both ikari chips at 24 kHz, each write queued before the output sample
// whose ticks reach it: every sample equals the native sample of its latest
// tick, feedback channels included
void test_render_24k_trace_exact(void) {
  static Ym3526Fm a, b;
  for (uint8_t chip = 0; chip < 2; chip++) {
    a.reset();
    b.reset();
    TickClock tc(b.fmRate(), OUT_RATE);
    size_t w = 0;
    uint32_t tick = 0;
    for (uint32_t i = 0; tick + 3 < IKARI.ticks; i++) {
      for (; w < IKARI.writes && IKARI.trace[w].tick <= tick; w++) {
        if (IKARI.trace[w].chip == chip) {
          a.writeData(IKARI.trace[w].reg, IKARI.trace[w].value);
          b.applyWrite(IKARI.trace[w].reg, IKARI.trace[w].value);
        }
      }
      int32_t s = 0;
      a.render(&s, 1, OUT_RATE);
      const uint32_t ticks = tc.next();
      int16_t ref = 0;
      for (uint32_t t = 0; t < ticks; t++) {
        ref = b.clock();
      }
      tick += ticks;
      if (s != ref) {
        char msg[80];
        snprintf(msg, sizeof(msg), "chip %u sample %u: got %d, native %d", chip, i, (int)s, ref);
        TEST_FAIL_MESSAGE(msg);
      }
    }
  }
}
#endif  // HAVE_TRACES

// a mark splits the queue: the writes behind it wait for the next render() call
// silence rendered in frame sized calls (the skip of a resting chip), then a
// note and rhythm keys: every sample equals a chip clocked tick by tick, so
// the skipped counters, LFOs, noise and phases are exact. FRAMES covers
// several PM chunks, AM periods and prepare() periods.
void test_render_24k_silence_exact(void) {
  static Ym3526Fm a, b;
  static const uint8_t SETUP[][2] = {{0xbd, 0xc0}, {0x23, 0xc1}, {0x31, 0x41}, {0x34, 0x41},
                                     {0x51, 0x00}, {0x54, 0x00}, {0x71, 0xf4}, {0x74, 0xf4},
                                     {0x91, 0x77}, {0x94, 0x77}, {0xa7, 0x80}, {0xb7, 0x09},
                                     {0xa8, 0x55}, {0xb8, 0x0a}};
  // snare only: its output reads the phases of the unkeyed HH and TC
  // operators, which ran through the whole silence
  static const uint8_t RHYTHM_KEYS[][2] = {{0xbd, 0xe8}};
  static const int FRAME = 64;
  static const int FRAMES = 700;
  a.reset();
  b.reset();
  queue(a, NOTE_PATCH, sizeof(NOTE_PATCH) / 2);
  queue(a, SETUP, sizeof(SETUP) / 2);
  apply(b, NOTE_PATCH, sizeof(NOTE_PATCH) / 2);
  apply(b, SETUP, sizeof(SETUP) / 2);

  TickClock tc(b.fmRate(), OUT_RATE);
  for (int f = 0; f < FRAMES; f++) {
    // a short note in the middle: the chip leaves and reenters the rest
    if (f == FRAMES / 2) {
      a.writeData(KEY_ON_CH0[0], KEY_ON_CH0[1]);
      b.applyWrite(KEY_ON_CH0[0], KEY_ON_CH0[1]);
    }
    if (f == FRAMES / 2 + 1) {
      a.writeData(KEY_OFF_CH0[0], KEY_OFF_CH0[1]);
      b.applyWrite(KEY_OFF_CH0[0], KEY_OFF_CH0[1]);
    }
    memset(out, 0, FRAME * sizeof(out[0]));
    a.render(out, FRAME, OUT_RATE);
    for (int i = 0; i < FRAME; i++) {
      TEST_ASSERT_EQUAL_INT32(latest(b, tc), out[i]);
    }
  }

  queue(a, RHYTHM_KEYS, 1);
  apply(b, RHYTHM_KEYS, 1);
  a.writeData(KEY_ON_CH0[0], KEY_ON_CH0[1]);
  b.applyWrite(KEY_ON_CH0[0], KEY_ON_CH0[1]);
  memset(out, 0, sizeof(out));
  a.render(out, OUT_RATE / 4, OUT_RATE);
  for (uint32_t i = 0; i < OUT_RATE / 4; i++) {
    TEST_ASSERT_EQUAL_INT32(latest(b, tc), out[i]);
  }
  TEST_ASSERT_GREATER_THAN_INT32(1000, peak(out, OUT_RATE / 4));
}

void test_marks_split_writes(void) {
  static Ym3526Fm a;
  a.reset();
  queue(a, NOTE_PATCH, sizeof(NOTE_PATCH) / 2);
  a.writeData(KEY_ON_CH0[0], KEY_ON_CH0[1]);
  a.writeMark();
  a.writeData(0x43, 0x3f); // carrier at maximum attenuation
  a.writeMark();

  memset(out, 0, sizeof(out));
  a.render(out, 64, OUT_RATE);
  TEST_ASSERT_GREATER_THAN_INT32(1000, peak(out + 32, 32));
  a.render(out + 64, 64, OUT_RATE);
  TEST_ASSERT_LESS_THAN_INT32(100, peak(out + 64, 64));
}

// key on and key off of one note in one frame, split by marks: the note
// sounds during the first call instead of vanishing
void test_key_on_off_same_frame(void) {
  static Ym3526Fm a;
  a.reset();
  queue(a, NOTE_PATCH, sizeof(NOTE_PATCH) / 2);
  a.writeData(KEY_ON_CH0[0], KEY_ON_CH0[1]);
  a.writeMark();
  a.writeData(KEY_OFF_CH0[0], KEY_OFF_CH0[1]);
  a.writeMark();

  memset(out, 0, sizeof(out));
  a.render(out, 64, OUT_RATE);
  a.render(out + 64, 64, OUT_RATE);
  TEST_ASSERT_GREATER_THAN_INT32(1000, peak(out, 64));
}

// key off + key on of a channel in one batch (no mark between) retriggers
// the note instead of collapsing to "still on"
void test_keyoff_keyon_batch_retriggers(void) {
  static Ym3526Fm a;
  // percussive (EG type 0), DR 15, SL 0, RR 15: silent after a few ms while held
  static const uint8_t SHORT[][2] = {{0x23, 0x01}, {0x63, 0xcf}, {0x83, 0x0f}};
  a.reset();
  queue(a, NOTE_PATCH, sizeof(NOTE_PATCH) / 2);
  queue(a, SHORT, 3);
  a.writeData(KEY_ON_CH0[0], KEY_ON_CH0[1]);
  memset(out, 0, sizeof(out));
  a.render(out, 4000, OUT_RATE);
  TEST_ASSERT_EQUAL_INT32(0, peak(out + 3936, 64));

  a.writeData(KEY_OFF_CH0[0], KEY_OFF_CH0[1]);
  a.writeData(KEY_ON_CH0[0], KEY_ON_CH0[1]);
  a.render(out, 64, OUT_RATE);
  TEST_ASSERT_GREATER_THAN_INT32(1000, peak(out, 64));
}

#ifdef HAVE_TRACES
// the largest write burst of one frame (one mark) fits the ring
void test_init_burst_fits(void) {
  const uint32_t ticks_per_frame = Ym3526Fm().fmRate() / 60;
  for (uint8_t chip = 0; chip < 2; chip++) {
    uint32_t frame = 0, burst = 0, largest = 0;
    for (size_t w = 0; w < IKARI.writes; w++) {
      if (IKARI.trace[w].chip != chip) {
        continue;
      }
      const uint32_t f = IKARI.trace[w].tick / ticks_per_frame;
      burst = f == frame ? burst + 1 : 1;
      frame = f;
      largest = burst > largest ? burst : largest;
    }
    TEST_ASSERT_LESS_THAN_UINT32(Ym3526Fm::RING_SIZE - 1, largest);
  }
}
#endif  // HAVE_TRACES

// a full ring drops the newest writes and counts them (one slot stays empty)
void test_overflow_counts(void) {
  static Ym3526Fm a;
  a.reset();
  for (int i = 0; i < Ym3526Fm::RING_SIZE + 10; i++) {
    a.writeData(0x40, (uint8_t)i);
  }
  TEST_ASSERT_EQUAL_UINT16(11, a.dropped());
}

#ifdef HAVE_TRACES
// informational, not asserted: host time of 1 s of the two ikari chips at
// 24 kHz vs the two 1943 YM2203 FM parts (device budget: 2 OPL chips < 3 ms
// per 16.7 ms frame on the video core)
static double secondsOf(void (*fn)()) {
  const clock_t t0 = clock();
  fn();
  return (double)(clock() - t0) / CLOCKS_PER_SEC;
}

static void opl2Chips() {
  static Ym3526Fm chips[2];
  for (uint8_t c = 0; c < 2; c++) {
    chips[c].reset();
  }
  size_t w = 0;
  for (uint32_t done = 0; done < OUT_RATE; done += 64) {
    const uint32_t tick = (uint64_t)done * chips[0].fmRate() / OUT_RATE;
    for (; w < IKARI.writes && IKARI.trace[w].tick <= tick; w++) {
      chips[IKARI.trace[w].chip].writeData(IKARI.trace[w].reg, IKARI.trace[w].value);
    }
    int32_t buf[64] = {};
    chips[0].render(buf, 64, OUT_RATE);
    chips[1].render(buf, 64, OUT_RATE);
  }
}

static void opn2Chips() {
  static Ym2203Fm chips[2];
  const size_t n = sizeof(YM_TRACE) / sizeof(YM_TRACE[0]);
  for (uint8_t c = 0; c < 2; c++) {
    chips[c].reset();
  }
  size_t w = 0;
  const uint32_t start = YM_REF_HEAD_START[0];
  for (; w < n && YM_TRACE[w].tick <= start; w++) {
    const YmTraceWrite &e = YM_TRACE[w];
    if (e.is_addr) {
      chips[e.chip].applyAddress(e.reg);
    } else {
      chips[e.chip].applyWrite(e.reg, e.value);
    }
  }
  for (uint32_t done = 0; done < OUT_RATE; done += 64) {
    const uint32_t tick = start + (uint64_t)done * chips[0].fmRate() / OUT_RATE;
    for (; w < n && YM_TRACE[w].tick <= tick; w++) {
      const YmTraceWrite &e = YM_TRACE[w];
      if (e.is_addr) {
        chips[e.chip].writeAddress(e.reg);
      } else {
        chips[e.chip].writeData(e.reg, e.value);
      }
    }
    int32_t buf[64] = {};
    chips[0].render(buf, 64, OUT_RATE);
    chips[1].render(buf, 64, OUT_RATE);
  }
}

void test_cost_vs_ym2203(void) {
  const double opl = secondsOf(opl2Chips);
  const double opn = secondsOf(opn2Chips);
  char msg[96];
  snprintf(msg, sizeof(msg), "1 s, 2 chips: OPL %.2f ms, OPN (1943) %.2f ms, ratio %.2f",
           opl * 1000, opn * 1000, opl / opn);
  TEST_MESSAGE(msg);
}
#endif  // HAVE_TRACES

#ifndef HAVE_TRACES
static void test_mame_traces(void) {
  TEST_IGNORE_MESSAGE("no ym3526_trace_*.h, local only");
}
#endif

int main(int, char **) {
  UNITY_BEGIN();
#ifndef HAVE_TRACES
  RUN_TEST(test_mame_traces);
#endif
#ifdef HAVE_TRACES
  RUN_TEST(test_ikari_chip0_matches_ymfm);
  RUN_TEST(test_ikari_chip1_matches_ymfm);
  RUN_TEST(test_athena_chip0_matches_ymfm);
  RUN_TEST(test_athena_chip1_matches_ymfm);
#endif  // HAVE_TRACES
  RUN_TEST(test_rhythm_toggle);
  RUN_TEST(test_fm_rate);
#ifdef HAVE_TRACES
  RUN_TEST(test_render_native_equals_clock);
#endif  // HAVE_TRACES
  RUN_TEST(test_render_24k_no_feedback_follows_latest_tick);
  RUN_TEST(test_render_24k_envelope_exact);
#ifdef HAVE_TRACES
  RUN_TEST(test_render_24k_trace_exact);
#endif  // HAVE_TRACES
  RUN_TEST(test_render_24k_silence_exact);
  RUN_TEST(test_marks_split_writes);
  RUN_TEST(test_key_on_off_same_frame);
  RUN_TEST(test_keyoff_keyon_batch_retriggers);
#ifdef HAVE_TRACES
  RUN_TEST(test_init_burst_fits);
#endif  // HAVE_TRACES
  RUN_TEST(test_overflow_counts);
#ifdef HAVE_TRACES
  RUN_TEST(test_cost_vs_ym2203);
#endif  // HAVE_TRACES
  return UNITY_END();
}
