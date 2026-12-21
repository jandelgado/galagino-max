#include <string.h>
#include <string>
#include <vector>
#include <unity.h>
#include "../../src/hal/rp2350/console_lines.h"

using namespace hal::console;

void setUp(void) {}
void tearDown(void) {}

static std::vector<std::string> out;

static void collect(const char *text, uint32_t len) {
  out.push_back(std::string(text, len));
}

template <uint32_t N>
static void putText(LineBuffer<N> &b, const char *s) {
  put(b, s, (int)strlen(s), collect);
}

// a line printed in pieces leaves as one write
void test_pieces_leave_as_one_line(void) {
  out.clear();
  LineBuffer<LINE_BYTES> b = {};
  putText(b, "@perf video frames=");
  putText(b, "12 hist=");
  TEST_ASSERT_EQUAL(0, out.size());
  putText(b, "3:4\nnext");
  TEST_ASSERT_EQUAL(1, out.size());
  TEST_ASSERT_EQUAL_STRING("@perf video frames=12 hist=3:4\n", out[0].c_str());
}

void test_two_lines_in_one_write(void) {
  out.clear();
  LineBuffer<LINE_BYTES> b = {};
  putText(b, "a\nb\n");
  TEST_ASSERT_EQUAL(2, out.size());
  TEST_ASSERT_EQUAL_STRING("a\n", out[0].c_str());
  TEST_ASSERT_EQUAL_STRING("b\n", out[1].c_str());
}

// a line longer than the buffer leaves in full buffers, nothing lost
void test_long_line_in_full_buffers(void) {
  out.clear();
  LineBuffer<LINE_BYTES> b = {};
  std::string text(LINE_BYTES + 10, 'x');
  text += "\n";
  putText(b, text.c_str());
  TEST_ASSERT_EQUAL(2, out.size());
  TEST_ASSERT_EQUAL(LINE_BYTES, out[0].size());
  TEST_ASSERT_EQUAL_STRING((std::string(10, 'x') + "\n").c_str(), out[1].c_str());
}

// the longest debug link reply (@perf, 80 buckets) leaves the video core as one write
void test_perf_reply_is_one_write(void) {
  out.clear();
  LineBuffer<VIDEO_LINE_BYTES> b = {};
  std::string text = "@perf emulation frames=1801 max=18573 hist=";
  for (uint32_t bucket = 0; bucket < 80; bucket++) {
    text += std::to_string(bucket) + ":1801,";
  }
  text += "\n";
  putText(b, text.c_str());
  TEST_ASSERT_EQUAL(1, out.size());
  TEST_ASSERT_EQUAL_STRING(text.c_str(), out[0].c_str());
}

static Ring ring;

static std::string pop(void) {
  char line[LINE_BYTES];
  const uint32_t n = popLine(ring, line, sizeof(line));
  return std::string(line, n);
}

// the drain takes one line at a time: output of the other core lands between lines only
void test_ring_pops_whole_lines(void) {
  ring = {};
  push(ring, "Nunchuk disconnected!\n", 22);
  push(ring, "ab\n", 3);
  TEST_ASSERT_EQUAL_STRING("Nunchuk disconnected!\n", pop().c_str());
  TEST_ASSERT_EQUAL_STRING("ab\n", pop().c_str());
  TEST_ASSERT_EQUAL_STRING("", pop().c_str());
}

void test_ring_wraps(void) {
  ring = {};
  const std::string line = std::string(100, 'y') + "\n";
  for (uint32_t i = 0; i < 3 * RING_BYTES / line.size(); i++) {
    push(ring, line.c_str(), (uint32_t)line.size());
    TEST_ASSERT_EQUAL_STRING(line.c_str(), pop().c_str());
  }
}

// a full ring drops whole lines: a cut line would glue to the next one
void test_ring_full_drops_whole_lines(void) {
  ring = {};
  const std::string line = std::string(99, 'z') + "\n";
  const uint32_t fit = RING_BYTES / (uint32_t)line.size();
  for (uint32_t i = 0; i < fit + 3; i++) {
    push(ring, line.c_str(), (uint32_t)line.size());
  }
  push(ring, "x\n", 2);  // room for this one is left

  for (uint32_t i = 0; i < fit; i++) {
    TEST_ASSERT_EQUAL_STRING(line.c_str(), pop().c_str());
  }
  TEST_ASSERT_EQUAL_STRING("x\n", pop().c_str());
  TEST_ASSERT_EQUAL_STRING("", pop().c_str());
}

int main(int, char **) {
  UNITY_BEGIN();
  RUN_TEST(test_pieces_leave_as_one_line);
  RUN_TEST(test_two_lines_in_one_write);
  RUN_TEST(test_long_line_in_full_buffers);
  RUN_TEST(test_perf_reply_is_one_write);
  RUN_TEST(test_ring_pops_whole_lines);
  RUN_TEST(test_ring_wraps);
  RUN_TEST(test_ring_full_drops_whole_lines);
  return UNITY_END();
}
