// MENU_FOCUS: 2x upscaling and strips of the 640x480 menu
#define MENU_FOCUS
#define HAL_VIDEO_NATIVE 1
#include "../menu_zoom_tests.h"

static int luma(int c) {
  const int n = native(c);
  return (77 * ((n >> 11) * 2) + 150 * (n >> 5 & 63) + 29 * ((n & 31) * 2)) >> 8;
}
// pixel by pixel definition of the 2x blend
static uint16_t reference(int x, int y) {
  const int dx = x & 1 ? 1 : -1;
  const int dy = y & 1 ? 1 : -1;
  const int own = source(x / 2, y / 2);
  const int side = source(x / 2 + dx, y / 2);
  const int over = source(x / 2, y / 2 + dy);
  const int across = source(x / 2 + dx, y / 2 + dy);
  const int d_side = abs(luma(side) - luma(over));
  const int d_own = abs(luma(own) - luma(across));
  // a tie: the four pixels of a step blend the same diagonal
  const bool useSide = d_side < d_own || (d_side == d_own && (x & 1) == (y & 1));
  const int c = native(own);
  return useSide ? blend(c, c, native(side), native(over)) : blend(c, c, c, native(across));
}

// blobs of flat color with noisy patches: both paths of rows()
static void test_smooth_matches_the_definition(void) {
  static logo_zoom::Smoother smoother = {};
  srand(1);
  for (int round = 0; round < 8; round++) {
    for (int c = 0; c < 16; c++) {
      palette[c] = rand();
    }
    for (int i = 0; i < 224 * 96 / 2; i++) {
      const int cell = (i % 112) / 12 + (i / 112) / 9 * 10;
      pixels[i] = cell % 3 ? (cell * 7 % 16) * 0x11 : rand();
    }
    smoother.setColors(palette);
    for (int row = -1; row < 96; row++) {
      uint16_t out[2][1 + 1 + 448 + 1];
      memset(out, 0x5a, sizeof(out));
      smoother.rows(pixels, row, out[0] + 2, out[1] + 2);
      for (int l = 0; l < 2; l++) {
        const int y = 2 * row + 1 + l;
        for (int x = 0; x < 448 && y >= 0 && y < 192; x++) {
          TEST_ASSERT_EQUAL_HEX16(reference(x, y), out[l][2 + x]);
        }
        TEST_ASSERT_EQUAL_HEX16(0x5a5a, out[l][0]);
        TEST_ASSERT_EQUAL_HEX16(0x5a5a, out[l][1]);
        TEST_ASSERT_EQUAL_HEX16(0x5a5a, out[l][450]);
      }
    }
  }
}

static void test_line_1x_is_exact(void) {
  for (int i = 0; i < 224 * 96 / 2; i++) {
    pixels[i] = i / 16 % 2 ? 0x33 : i * 37;  // flat and mixed
  }
  for (int c = 0; c < 16; c++) {
    palette[c] = c + 1;
  }
  uint16_t out[224];
  for (int y = 0; y < 96; y++) {
    logo_zoom::stretch(pixels, palette, y, 224, out);
    for (int x = 0; x < 224; x++) {
      TEST_ASSERT_EQUAL_HEX16(source(x, y) + 1, out[x]);
    }
  }
}

// the strips join the line pairs: the menu shows the definition's pixels
static void test_menu_shows_the_blend(void) {
  open(1, 1);
  settle();
  fillLogo(1, 2);
  frame();
  for (int y = 0; y < 192; y++) {
    for (int x = 0; x < 448; x++) {
      TEST_ASSERT_EQUAL_HEX16(reference(x, y), screen[144 + y][8 + x]);
    }
  }
}

int main(int, char **) {
  UNITY_BEGIN();
  runZoomTests();
  RUN_TEST(test_smooth_matches_the_definition);
  RUN_TEST(test_line_1x_is_exact);
  RUN_TEST(test_menu_shows_the_blend);
  return UNITY_END();
}
