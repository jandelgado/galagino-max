#include <unity.h>
#include "../../src/hal/rp2350/dvi/island_schedule.h"
#include "../../src/hal/rp2350/dvi/sample_ring.h"

using namespace hal::hdmi;
using hal::dvi::V_TOTAL;

void setUp(void) {}
void tearDown(void) {}

struct Counts {
  uint32_t keep, null_packet, acr, avi, audio_info, samples;
};

// One frame from scanline 1 to V_TOTAL - 1 and line 0, as a scanout without
// folding sends it; every line has its own buffer that held a null island.
static Counts frame(IslandSchedule &s) {
  Counts c = {0, 0, 0, 0, 0, 0};
  for (uint32_t i = 1; i <= V_TOTAL; i++) {
    const uint32_t line = i % V_TOTAL;
    Held held = hal::dvi::inVsyncPulse(line) ? Held::NULL_PULSE : Held::NULL_OFF;
    scheduleLine(s);
    switch (pickIsland(s, line, held)) {
    case Island::KEEP: c.keep++; break;
    case Island::NULL_PACKET: c.null_packet++; break;
    case Island::ACR: c.acr++; break;
    case Island::AVI: c.avi++; break;
    case Island::AUDIO_INFO: c.audio_info++; break;
    case Island::SAMPLES: c.samples++; break;
    }
  }
  return c;
}

// 48000 / 60 / 4 sample packets a frame; ACR on line 10 and the back porch
// lines that are multiples of 4 (12..44: 12, 16, ..., 44 = 9); one AVI, one
// audio InfoFrame
void test_frame_packet_counts(void) {
  IslandSchedule s = {};
  frame(s);  // the meter starts empty: count a settled frame
  const Counts c = frame(s);
  TEST_ASSERT_EQUAL_UINT32(200, c.samples);
  TEST_ASSERT_EQUAL_UINT32(10, c.acr);
  TEST_ASSERT_EQUAL_UINT32(1, c.avi);
  TEST_ASSERT_EQUAL_UINT32(1, c.audio_info);
  TEST_ASSERT_EQUAL_UINT32(V_TOTAL - 212, c.keep + c.null_packet);
}

void test_fixed_packet_lines(void) {
  IslandSchedule s = {};
  Held held = Held::OTHER;
  TEST_ASSERT_EQUAL(Island::AVI, pickIsland(s, 1, held));
  TEST_ASSERT_EQUAL(Island::AUDIO_INFO, pickIsland(s, 2, held));
  TEST_ASSERT_EQUAL(Island::ACR, pickIsland(s, 10, held));
  TEST_ASSERT_EQUAL(Island::ACR, pickIsland(s, 44, held));
  TEST_ASSERT_EQUAL(Island::NULL_PACKET, pickIsland(s, 45, held));
  TEST_ASSERT_EQUAL(Held::NULL_OFF, held);
}

// same buffer, two null lines in a row: written once
void test_null_written_once(void) {
  IslandSchedule s = {};
  Held held = Held::OTHER;
  TEST_ASSERT_EQUAL(Island::NULL_PACKET, pickIsland(s, 100, held));
  TEST_ASSERT_EQUAL(Island::KEEP, pickIsland(s, 101, held));
}

// a buffer holding the vsync-off null island needs the pulse one on line 11
void test_vsync_pulse_null_differs(void) {
  IslandSchedule s = {};
  Held held = Held::NULL_OFF;
  TEST_ASSERT_EQUAL(Island::NULL_PACKET, pickIsland(s, 11, held));
  TEST_ASSERT_EQUAL(Held::NULL_PULSE, held);
}

// a packet line leaves the buffer holding something else
void test_packet_clears_held(void) {
  IslandSchedule s = {};
  for (uint32_t i = 0; i < PACKET_SAMPLES; i++) {
    scheduleLine(s);
  }
  Held held = Held::NULL_OFF;
  TEST_ASSERT_EQUAL(Island::SAMPLES, pickIsland(s, 100, held));
  TEST_ASSERT_EQUAL(Held::OTHER, held);
}

// each 24 kHz sample is sent twice; an empty ring sends silence and counts
void test_samples_from_ring(void) {
  IslandSchedule s = {};
  hal::hdmi::SampleRing ring;
  const int16_t in[2] = {1000, -1000};
  TEST_ASSERT_TRUE(ring.push(in, 2));

  // subpacket k bytes 1, 2: sample k, low byte first
  Packet p;
  nextSamples(s, p, ring);
  const int16_t want[PACKET_SAMPLES] = {1000, 1000, -1000, -1000};
  for (uint32_t k = 0; k < PACKET_SAMPLES; k++) {
    TEST_ASSERT_EQUAL_INT16(want[k], (int16_t)(p.sub[k][1] | p.sub[k][2] << 8));
  }
  TEST_ASSERT_EQUAL_UINT32(0, s.underruns);
  TEST_ASSERT_EQUAL_UINT32(PACKET_SAMPLES, s.cs_frame);

  nextSamples(s, p, ring);
  TEST_ASSERT_EQUAL_UINT32(1, s.underruns);
  TEST_ASSERT_EQUAL_INT16(0, (int16_t)(p.sub[0][1] | p.sub[0][2] << 8));
}

int main(int, char **) {
  UNITY_BEGIN();
  RUN_TEST(test_frame_packet_counts);
  RUN_TEST(test_fixed_packet_lines);
  RUN_TEST(test_null_written_once);
  RUN_TEST(test_vsync_pulse_null_differs);
  RUN_TEST(test_packet_clears_held);
  RUN_TEST(test_samples_from_ring);
  return UNITY_END();
}
