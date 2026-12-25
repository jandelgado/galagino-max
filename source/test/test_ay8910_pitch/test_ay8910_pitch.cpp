// Ay8910 counters as MAME ay8910.cpp: noise period 0 counts as 1, and a
// period shorter than one output sample leaves no backlog for the next one.
#include <string.h>
#include <unity.h>

#include "../../src/emulation/ay8910.cpp"

void setUp(void) {}
void tearDown(void) {}

static const uint8_t INC = 8;
static const uint8_t GAIN = 5;
static const int SECOND = 24000;
static int16_t out[SECOND];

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

static void render(Ay8910 &ay, const Regs &regs, int n) {
  for (int i = 0; i < n; i += AUDIO_CHUNK) {
    ay.render(regs.r, out + i, AUDIO_CHUNK);
  }
}

static int edges(int n) {
  int e = 0;
  for (int i = 1; i < n; i++) {
    e += out[i] != out[i - 1];
  }
  return e;
}

static void test_noise_period_0_is_period_1(void) {
  static int16_t expect[SECOND];
  Ay8910 one(INC, GAIN), zero(INC, GAIN);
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
  Ay8910 ay(INC, GAIN);
  render(ay, Regs(TONE_A, 2, 0), SETTLE);
  render(ay, Regs(TONE_A, 200, 0), START);
  TEST_ASSERT_INT_WITHIN(1, START / 25, edges(START));
}

// a period cut short mid-count: no burst of toggles, only the rest of the
// old count (2 edges at most)
static void test_no_backlog_when_period_shrinks(void) {
  Ay8910 ay(INC, GAIN);
  render(ay, Regs(TONE_A, 4095, 0), 7 * AUDIO_CHUNK);   // count 3584
  render(ay, Regs(TONE_A, 200, 0), START);
  TEST_ASSERT_INT_WITHIN(2, START / 25, edges(START));
}

// after period 1 the noise runs at the rate of its new period
static void test_no_noise_backlog(void) {
  Ay8910 fresh(INC, GAIN), after(INC, GAIN);
  render(fresh, Regs(NOISE_A, 0, 31), SECOND);
  const int perStart = edges(SECOND) * START / SECOND;
  render(after, Regs(NOISE_A, 0, 1), SETTLE);
  render(after, Regs(NOISE_A, 0, 31), START);
  TEST_ASSERT_INT_WITHIN(perStart / 3, perStart, edges(START));
}

int main(int, char **) {
  UNITY_BEGIN();
  RUN_TEST(test_noise_period_0_is_period_1);
  RUN_TEST(test_no_tone_backlog);
  RUN_TEST(test_no_backlog_when_period_shrinks);
  RUN_TEST(test_no_noise_backlog);
  return UNITY_END();
}
