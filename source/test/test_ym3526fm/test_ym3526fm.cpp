#include <stdio.h>
#include <string.h>
#include <unity.h>

#include "../../src/emulation/fm_common.cpp"
#include "../../src/emulation/ym3526fm.cpp"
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
  return UNITY_END();
}
