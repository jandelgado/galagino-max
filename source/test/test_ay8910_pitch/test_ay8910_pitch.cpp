// Ay8910 rates and counters as MAME ay8910.cpp: tone clock / (16 * period),
// noise shift clock / (16 * period) with period 0 as 1, triangle envelope
// clock / (512 * period); a period shorter than one output sample leaves
// no backlog for the next one.
#include <string.h>
#include <unity.h>

#include "../../src/emulation/ay8910.cpp"

void setUp(void) {}
void tearDown(void) {}

static const uint32_t CLOCKS[] = {894886, 1500000, 1536000, 1789772, 2000000};
static const uint32_t CLOCK = 1536000;   // 8 counts per output sample
static const uint8_t GAIN = 5;
static const int SECOND = 24000;
static int16_t out[20 * SECOND];

static const uint8_t TONE_A = 0x3e;   // R7
static const uint8_t NOISE_A = 0x37;

// voice A at full volume
struct Regs {
  uint8_t r[Ay8910::REG_COUNT];
  Regs(uint8_t mixer, uint16_t tone, uint8_t noise) {
    memset(r, 0, sizeof(r));
    r[0] = tone & 0xff;
    r[1] = tone >> 8;
    r[6] = noise;
    r[7] = mixer;
    r[8] = 15;
  }
};

// voice A plays the envelope level (tone period 0)
static Regs envelopeRegs(uint8_t shape, uint16_t period) {
  Regs regs(TONE_A, 0, 0);
  regs.r[8] = 0x10;
  regs.r[11] = period & 0xff;
  regs.r[12] = period >> 8;
  regs.r[13] = shape;
  return regs;
}

static void render(Ay8910 &ay, const Regs &regs, int n) {
  for (int r = 0; r < Ay8910::REG_COUNT; r++) {
    ay.write(r, regs.r[r]);
  }
  for (int i = 0; i < n; i += AUDIO_CHUNK) {
    ay.render(out + i, AUDIO_CHUNK);
  }
}

static int edges(int n) {
  int e = 0;
  for (int i = 1; i < n; i++) {
    e += out[i] != out[i - 1];
  }
  return e;
}

// frequency from the first to the last rise through `level`
static float frequency(int n, int16_t level) {
  int first = -1, last = 0, cycles = -1;
  for (int i = 1; i < n; i++) {
    if (out[i - 1] < level && out[i] >= level) {
      first = first < 0 ? i : first;
      last = i;
      cycles++;
    }
  }
  return cycles * (float)SECOND / (last - first);
}

static void assertHz(float expect, float hz) {
  TEST_ASSERT_FLOAT_WITHIN(expect / 1000, expect, hz);
}

static const int LONG = 10 * SECOND;

static void test_tone_frequency(void) {
  static const uint16_t PERIODS[] = {100, 431};
  for (uint32_t clock : CLOCKS) {
    for (uint16_t period : PERIODS) {
      Ay8910 ay(clock, GAIN);
      render(ay, Regs(TONE_A, period, 0), LONG);
      assertHz(clock / (16.0f * period), frequency(LONG, 1));
    }
  }
}

static void test_envelope_frequency(void) {
  static const uint8_t TRIANGLE = 0x0e;
  for (uint32_t clock : CLOCKS) {
    Ay8910 ay(clock, GAIN);
    render(ay, envelopeRegs(TRIANGLE, 45), LONG);
    assertHz(clock / (512.0f * 45), frequency(LONG, 8 * GAIN));
  }
}

// the longest envelope: 2 * 65535 counts per step
static void test_longest_envelope(void) {
  static const uint8_t DECAY = 0x08;
  const int step = 2 * 65535 / 8;   // samples
  Ay8910 ay(CLOCK, GAIN);
  render(ay, envelopeRegs(DECAY, 0xffff), 3 * step);
  TEST_ASSERT_EQUAL(15 * GAIN, out[step - 2]);
  TEST_ASSERT_EQUAL(14 * GAIN, out[step + 2]);
  TEST_ASSERT_EQUAL(13 * GAIN, out[2 * step + 2]);
}

// the 17 bit shift register repeats after 131071 shifts
static void test_noise_repeat_time(void) {
  static const uint8_t PERIOD = 8;   // less than one shift per sample
  static const int COMPARE = SECOND / 3;
  for (uint32_t clock : CLOCKS) {
    const float expect = 131071.0f * 16 * PERIOD / clock * SECOND;
    Ay8910 ay(clock, GAIN);
    render(ay, Regs(NOISE_A, 0, PERIOD), (int)(expect * 1.002f) + COMPARE);
    int best = 0, bestLag = 0;
    for (int lag = expect * 0.998f; lag < expect * 1.002f; lag++) {
      int same = 0;
      for (int i = 0; i < COMPARE; i++) {
        same += out[i] == out[i + lag];
      }
      if (same > best) {
        best = same;
        bestLag = lag;
      }
    }
    // chance: 50 %; no 100 % as the repeat time is no whole sample
    TEST_ASSERT_GREATER_THAN(COMPARE * 6 / 10, best);
    TEST_ASSERT_FLOAT_WITHIN(expect / 1000, expect, bestLag);
  }
}

static void test_noise_period_0_is_period_1(void) {
  static int16_t expect[SECOND];
  Ay8910 one(CLOCK, GAIN), zero(CLOCK, GAIN);
  render(one, Regs(NOISE_A, 0, 1), SECOND);
  memcpy(expect, out, sizeof(expect));
  render(zero, Regs(NOISE_A, 0, 0), SECOND);
  TEST_ASSERT_GREATER_THAN(SECOND / 4, edges(SECOND));
  TEST_ASSERT_EQUAL_INT16_ARRAY(expect, out, SECOND);
}

static const int SETTLE = SECOND / 2 / AUDIO_CHUNK * AUDIO_CHUNK;
static const int START = 15 * AUDIO_CHUNK;   // 40 ms

// period 200 toggles every 25 samples, also right after an inaudible tone
static void test_no_tone_backlog(void) {
  Ay8910 ay(CLOCK, GAIN);
  render(ay, Regs(TONE_A, 2, 0), SETTLE);
  render(ay, Regs(TONE_A, 200, 0), START);
  TEST_ASSERT_INT_WITHIN(1, START / 25, edges(START));
}

// a period cut short mid-count: no burst of toggles, only the rest of the
// old count (2 edges at most)
static void test_no_backlog_when_period_shrinks(void) {
  Ay8910 ay(CLOCK, GAIN);
  render(ay, Regs(TONE_A, 4095, 0), 7 * AUDIO_CHUNK);   // count 3584
  render(ay, Regs(TONE_A, 200, 0), START);
  TEST_ASSERT_INT_WITHIN(2, START / 25, edges(START));
}

// after period 1 the noise runs at the rate of its new period
static void test_no_noise_backlog(void) {
  Ay8910 fresh(CLOCK, GAIN), after(CLOCK, GAIN);
  render(fresh, Regs(NOISE_A, 0, 31), SECOND);
  const int perStart = edges(SECOND) * START / SECOND;
  render(after, Regs(NOISE_A, 0, 1), SETTLE);
  render(after, Regs(NOISE_A, 0, 31), START);
  TEST_ASSERT_INT_WITHIN(perStart / 3, perStart, edges(START));
}

int main(int, char **) {
  UNITY_BEGIN();
  RUN_TEST(test_tone_frequency);
  RUN_TEST(test_envelope_frequency);
  RUN_TEST(test_longest_envelope);
  RUN_TEST(test_noise_repeat_time);
  RUN_TEST(test_noise_period_0_is_period_1);
  RUN_TEST(test_no_tone_backlog);
  RUN_TEST(test_no_backlog_when_period_shrinks);
  RUN_TEST(test_no_noise_backlog);
  return UNITY_END();
}
