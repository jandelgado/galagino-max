#include <string.h>
#include <unity.h>
#include "../../src/machines/williams/williams_video.h"

void setUp(void) {}
void tearDown(void) {}

static const int NATIVE_WIDTH = 292;

template <uint16_t W>
static void checkLayout(const ColumnLayout &l, int expectCount) {
  ColumnMap<W> m;
  m.build(l);
  TEST_ASSERT_EQUAL(expectCount, m.count());
  TEST_ASSERT_TRUE(m.left() + m.count() <= W);
  for (int i = 0; i < m.count(); i++) {
    const int last = m.src(i) + (m.merge(i) ? 1 : 0);
    TEST_ASSERT_TRUE(last < NATIVE_WIDTH);
  }
}

void test_layouts_fit_240(void) {
  checkLayout<240>(DEFENDER_COLUMNS, 239);
  checkLayout<240>(ROBOTRON_COLUMNS, 239);
  checkLayout<240>(JOUST_COLUMNS, 239);
  checkLayout<240>(BUBBLES_COLUMNS, 240);
}

// DVI: 1 of 8 dropped (292 -> 256), robotron 1 of 12 (278 -> 255)
void test_layouts_fit_256(void) {
  checkLayout<256>(DEFENDER_COLUMNS_256, 256);
  checkLayout<256>(ROBOTRON_COLUMNS_256, 255);
  checkLayout<256>(JOUST_COLUMNS_256, 256);
  checkLayout<256>(BUBBLES_COLUMNS_256, 256);

  ColumnMap<256> m;
  m.build(DEFENDER_COLUMNS_256);
  TEST_ASSERT_EQUAL(0, m.left());
  TEST_ASSERT_EQUAL(291, m.src(255));
  TEST_ASSERT_EQUAL(4, m.src(4));
  TEST_ASSERT_TRUE(m.merge(4));
  TEST_ASSERT_EQUAL(6, m.src(5));
}

// the sink (x 8..275, MAME frames) is not cropped
template <uint16_t W>
static void checkSink(const ColumnLayout &l) {
  ColumnMap<W> m;
  m.build(l);
  const int last = m.count() - 1;
  TEST_ASSERT_TRUE(m.src(0) <= 8);
  TEST_ASSERT_TRUE(m.src(last) + (m.merge(last) ? 1 : 0) >= 275);
}

void test_bubbles_shows_the_whole_sink(void) {
  checkSink<240>(BUBBLES_COLUMNS);
  checkSink<256>(BUBBLES_COLUMNS_256);
}

void test_defender_drops_3_and_8_of_11(void) {
  ColumnMap<240> m;
  m.build(DEFENDER_COLUMNS);
  // kept 0,1,2 (2 merges 3), 4..7 (7 merges 8), 9, 10, 11 ...
  TEST_ASSERT_EQUAL(2, m.src(2));
  TEST_ASSERT_TRUE(m.merge(2));
  TEST_ASSERT_EQUAL(4, m.src(3));
  TEST_ASSERT_FALSE(m.merge(3));
  TEST_ASSERT_EQUAL(9, m.src(7));
}

void test_pixel_nibbles(void) {
  const uint8_t row[2] = { 0xab, 0xcd };
  TEST_ASSERT_EQUAL_HEX8(0x0a, williamsPixel(row, 0));
  TEST_ASSERT_EQUAL_HEX8(0x0b, williamsPixel(row, 1));
  TEST_ASSERT_EQUAL_HEX8(0x0d, williamsPixel(row, 3));
}

static uint8_t vram[0xc000];
static uint8_t bufA[Scanout::BUF_BYTES], bufB[Scanout::BUF_BYTES];

void test_capture_copies_visible_lines_to_back(void) {
  Scanout s;
  s.attach(bufA, bufB);
  s.clear();
  memset(vram, 0, sizeof(vram));
  vram[3 * 256 + 7] = 0x12;     // byte column 3, line 7 = row 0, col 0
  vram[(3 + 145) * 256 + 246] = 0x34;
  const uint8_t pal[16] = { 9 };
  for (int line = 0; line < Scanout::LINES; line += Scanout::BAND_LINES) {
    s.capture(vram, 3, line, Scanout::BAND_LINES, pal);
  }
  const uint8_t shown = s.front();
  s.flip();
  TEST_ASSERT_NOT_EQUAL(shown, s.front());
  const uint8_t *f = s.frame(s.front());
  TEST_ASSERT_EQUAL_HEX8(0x12, f[0]);
  TEST_ASSERT_EQUAL_HEX8(0x34, f[239 * Scanout::COLS + 145]);
  TEST_ASSERT_EQUAL(9, s.palette(s.front(), 100)[0]);
  TEST_ASSERT_EQUAL_HEX8(0x00, s.frame(shown)[0]);  // front untouched while capturing
}

// every visible byte lands at its row and column, also from an unaligned VRAM
static void captureAll(const uint8_t *v) {
  Scanout s;
  s.attach(bufA, bufB);
  s.clear();
  const uint8_t pal[16] = { 0 };
  for (int line = 0; line < Scanout::LINES; line += Scanout::BAND_LINES) {
    s.capture(v, 3, line, Scanout::BAND_LINES, pal);
  }
  s.flip();
  const uint8_t *f = s.frame(s.front());
  for (int row = 0; row < Scanout::ROWS; row++) {
    for (int c = 0; c < Scanout::COLS; c++) {
      TEST_ASSERT_EQUAL_HEX8(v[(3 + c) * 256 + row + Scanout::FIRST_LINE],
                             f[row * Scanout::COLS + c]);
    }
  }
}

void test_capture_maps_every_byte(void) {
  for (uint32_t i = 0; i < sizeof(vram); i++) {
    vram[i] = (uint8_t)(i * 2654435761u >> 24);
  }
  captureAll(vram);
  captureAll(vram + 1);
}

void test_double_flip_returns_to_first_buffer(void) {
  Scanout s;
  s.attach(bufA, bufB);
  const uint8_t f0 = s.front();
  s.flip();
  s.flip();
  TEST_ASSERT_EQUAL(f0, s.front());
}

// ROT270, 2 native columns cropped per end: panel row 0 = native x 289,
// row 287 = native x 2; panel column c = scanout row c
void test_upright_mapping(void) {
  TEST_ASSERT_EQUAL_UINT16(289, uprightX(0));
  TEST_ASSERT_EQUAL_UINT16(2, uprightX(287));
}

int main(int, char **) {
  UNITY_BEGIN();
  RUN_TEST(test_layouts_fit_240);
  RUN_TEST(test_layouts_fit_256);
  RUN_TEST(test_bubbles_shows_the_whole_sink);
  RUN_TEST(test_defender_drops_3_and_8_of_11);
  RUN_TEST(test_pixel_nibbles);
  RUN_TEST(test_capture_copies_visible_lines_to_back);
  RUN_TEST(test_capture_maps_every_byte);
  RUN_TEST(test_double_flip_returns_to_first_buffer);
  RUN_TEST(test_upright_mapping);
  return UNITY_END();
}
