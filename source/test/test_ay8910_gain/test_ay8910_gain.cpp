// Ay8910::setChannelGain scales one voice (MCR SSIO duty-cycle volume).
#include <stdlib.h>
#include <unity.h>

#include "../../src/emulation/ay8910.cpp"

void setUp(void) {}
void tearDown(void) {}

static const uint32_t CLOCK = 2000000;

// voice 0 square tone, full volume, others silent
static const uint8_t TONE[16] = {0x40, 0, 0, 0, 0, 0, 0, 0x3e, 0x0f};

static void load(Ay8910 &ay, const uint8_t *regs) {
  for (int r = 0; r < Ay8910::REG_COUNT; r++) {
    ay.write(r, regs[r]);
  }
}

static int peak(Ay8910 &ay) {
  int16_t out[AUDIO_CHUNK];
  load(ay, TONE);
  ay.render(out, AUDIO_CHUNK);
  int p = 0;
  for (int i = 0; i < AUDIO_CHUNK; i++) {
    if (abs(out[i]) > p) {
      p = abs(out[i]);
    }
  }
  return p;
}

static void test_default_gain_unchanged(void) {
  Ay8910 ay(CLOCK, 2);
  TEST_ASSERT_EQUAL(2 * 15, peak(ay));
}

static void test_half_gain_halves_voice(void) {
  Ay8910 ay(CLOCK, 2);
  ay.setChannelGain(0, 8);
  TEST_ASSERT_EQUAL(15, peak(ay));
}

static void test_other_voice_gain_no_effect(void) {
  Ay8910 ay(CLOCK, 2);
  ay.setChannelGain(1, 0);
  TEST_ASSERT_EQUAL(2 * 15, peak(ay));
}

// Noise only on a voice whose tone period is 0: the tone is off, the
// period does not matter (Super Cobra helicopter).
static void test_noise_only_voice_with_zero_period(void) {
  static const uint8_t NOISE[16] = {0, 0, 0, 0, 0, 0, 8, 0x2f, 0, 0x0f};  // voice B, tone off
  Ay8910 ay(CLOCK, 2);
  int16_t out[AUDIO_CHUNK];
  load(ay, NOISE);
  ay.render(out, AUDIO_CHUNK);
  int p = 0;
  for (int i = 0; i < AUDIO_CHUNK; i++) {
    p = abs(out[i]) > p ? abs(out[i]) : p;
  }
  TEST_ASSERT_EQUAL(2 * 15, p);
}

// 720 Hz low-pass on a 6 kHz square: the voice is mostly gone
static void test_lowpass_cuts_high_tone(void) {
  static const uint8_t HIGH[16] = {20, 0, 0, 0, 0, 0, 0, 0x3e, 0x0f};  // toggles every 2 samples
  Ay8910 plain(CLOCK, 2), filtered(CLOCK, 2);
  filtered.setLowpass(0, 720);
  int16_t out[AUDIO_CHUNK];
  load(plain, HIGH);
  load(filtered, HIGH);
  plain.render(out, AUDIO_CHUNK);
  filtered.render(out, AUDIO_CHUNK);  // settle
  const int plain_peak = peak(plain);
  int p = 0;
  filtered.render(out, AUDIO_CHUNK);
  for (int i = 0; i < AUDIO_CHUNK; i++) {
    p = abs(out[i]) > p ? abs(out[i]) : p;
  }
  TEST_ASSERT_LESS_THAN(plain_peak / 2, p);
}

static int peakAt(uint8_t volume, uint8_t flags) {
  uint8_t regs[16];
  for (int r = 0; r < 16; r++) {
    regs[r] = TONE[r];
  }
  regs[8] = volume;
  Ay8910 ay(CLOCK, 5, flags);
  int16_t out[AUDIO_CHUNK];
  load(ay, regs);
  ay.render(out, AUDIO_CHUNK);
  int p = 0;
  for (int i = 0; i < AUDIO_CHUNK; i++) {
    p = abs(out[i]) > p ? abs(out[i]) : p;
  }
  return p;
}

// LOG_VOLUME: ymfm's amplitudes (level 15 = 16382) at 75 = 15 * gain
static void test_log_volume_follows_the_chip(void) {
  TEST_ASSERT_EQUAL(75, peakAt(15, Ay8910::LOG_VOLUME));  // as linear
  TEST_ASSERT_EQUAL(55, peakAt(14, Ay8910::LOG_VOLUME));  // 11976
  TEST_ASSERT_EQUAL(14, peakAt(10, Ay8910::LOG_VOLUME));  // 3081
  TEST_ASSERT_EQUAL(7, peakAt(8, Ay8910::LOG_VOLUME));    // 1595
  TEST_ASSERT_EQUAL(0, peakAt(0, Ay8910::LOG_VOLUME));
}

static void test_default_volume_is_linear(void) {
  TEST_ASSERT_EQUAL(40, peakAt(8, 0));
}

int main(int, char **) {
  UNITY_BEGIN();
  RUN_TEST(test_default_gain_unchanged);
  RUN_TEST(test_half_gain_halves_voice);
  RUN_TEST(test_other_voice_gain_no_effect);
  RUN_TEST(test_noise_only_voice_with_zero_period);
  RUN_TEST(test_lowpass_cuts_high_tone);
  RUN_TEST(test_log_volume_follows_the_chip);
  RUN_TEST(test_default_volume_is_linear);
  return UNITY_END();
}
