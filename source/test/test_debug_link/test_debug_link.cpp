#include <unity.h>

// DebugLink: console lines to commands; FrameStats: frame time histogram.
#include "../../src/hal/hal.h"
#include "../../src/debug/debug_link.cpp"

void setUp(void) {}
void tearDown(void) {}

static DebugLink link;

// polls until the typed input is used up, returns the last command
static DebugLink::Command type(const char *text) {
  hal::host::consoleType(text);
  DebugLink::Command last = {DebugLink::NONE, 0};
  for (int i = 0; i < 16; i++) {
    const DebugLink::Command cmd = link.poll();
    if (cmd.kind != DebugLink::NONE) {
      last = cmd;
    }
  }
  return last;
}

static void test_no_input_no_command(void) {
  TEST_ASSERT_EQUAL(DebugLink::NONE, link.poll().kind);
}

static void test_commands(void) {
  TEST_ASSERT_EQUAL(DebugLink::INFO, type("@info\n").kind);
  TEST_ASSERT_EQUAL(DebugLink::PERF, type("@perf\r\n").kind);

  DebugLink::Command cmd = type("@game 17\n");
  TEST_ASSERT_EQUAL(DebugLink::GAME, cmd.kind);
  TEST_ASSERT_EQUAL(17, cmd.arg);

  cmd = type("@game menu\n");
  TEST_ASSERT_EQUAL(DebugLink::GAME, cmd.kind);
  TEST_ASSERT_EQUAL(DebugLink::MENU, cmd.arg);

  cmd = type("@sound 1\n");
  TEST_ASSERT_EQUAL(DebugLink::SOUND, cmd.kind);
  TEST_ASSERT_EQUAL(1, cmd.arg);

  cmd = type("@prof 1\n");
  TEST_ASSERT_EQUAL(DebugLink::PROF, cmd.kind);
  TEST_ASSERT_EQUAL(1, cmd.arg);
  TEST_ASSERT_EQUAL(0, type("@prof 0\n").arg);
}

// a line may arrive in pieces over several frames
static void test_split_line(void) {
  TEST_ASSERT_EQUAL(DebugLink::NONE, type("@ga").kind);
  const DebugLink::Command cmd = type("me 3\n");
  TEST_ASSERT_EQUAL(DebugLink::GAME, cmd.kind);
  TEST_ASSERT_EQUAL(3, cmd.arg);
}

static void test_rejects(void) {
  TEST_ASSERT_EQUAL(DebugLink::NONE, type("info\n").kind);        // no prefix
  TEST_ASSERT_EQUAL(DebugLink::NONE, type("@nope\n").kind);
  TEST_ASSERT_EQUAL(DebugLink::NONE, type("@game\n").kind);
  TEST_ASSERT_EQUAL(DebugLink::NONE, type("@game -2\n").kind);
  TEST_ASSERT_EQUAL(DebugLink::NONE, type("@game 3x\n").kind);
  TEST_ASSERT_EQUAL(DebugLink::NONE, type("@sound 2\n").kind);
  TEST_ASSERT_EQUAL(DebugLink::NONE, type("@perf now\n").kind);
  TEST_ASSERT_EQUAL(DebugLink::NONE, type("@prof\n").kind);
  TEST_ASSERT_EQUAL(DebugLink::NONE, type("@prof 2\n").kind);
}

// an overlong line is dropped whole, the next line works
static void test_overlong_line(void) {
  TEST_ASSERT_EQUAL(DebugLink::NONE, type("@game 1111111111111111111111111111111111\n").kind);
  TEST_ASSERT_EQUAL(DebugLink::INFO, type("@info\n").kind);
}

static void test_stats_buckets(void) {
  FrameStats stats;
  stats.add(0);
  stats.add(249);
  stats.add(250);
  stats.add(13400);
  stats.add(1000000); // beyond the histogram: last bucket

  TEST_ASSERT_EQUAL_UINT32(5, stats.frames());
  TEST_ASSERT_EQUAL_UINT32(1000000, stats.maxUs());
  TEST_ASSERT_EQUAL_UINT16(2, stats.frames(0));
  TEST_ASSERT_EQUAL_UINT16(1, stats.frames(1));
  TEST_ASSERT_EQUAL_UINT16(1, stats.frames(13400 / FrameStats::BUCKET_US));
  TEST_ASSERT_EQUAL_UINT16(1, stats.frames(FrameStats::BUCKETS - 1));
}

// clear() takes effect for the reader at once, for the writer on its next frame
static void test_stats_clear(void) {
  FrameStats stats;
  stats.add(5000);
  stats.clear();
  TEST_ASSERT_EQUAL_UINT32(0, stats.frames());
  TEST_ASSERT_EQUAL_UINT32(0, stats.maxUs());

  stats.add(300);
  TEST_ASSERT_EQUAL_UINT32(1, stats.frames());
  TEST_ASSERT_EQUAL_UINT32(300, stats.maxUs());
  TEST_ASSERT_EQUAL_UINT16(0, stats.frames(5000 / FrameStats::BUCKET_US));
}

int main(void) {
  UNITY_BEGIN();
  RUN_TEST(test_no_input_no_command);
  RUN_TEST(test_commands);
  RUN_TEST(test_split_line);
  RUN_TEST(test_rejects);
  RUN_TEST(test_overlong_line);
  RUN_TEST(test_stats_buckets);
  RUN_TEST(test_stats_clear);
  return UNITY_END();
}
