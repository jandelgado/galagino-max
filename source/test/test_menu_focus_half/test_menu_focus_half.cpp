// MENU_FOCUS_HALF: downscaling of the 240 pixel menu
#define MENU_FOCUS_HALF
#include "../menu_zoom_tests.h"

// at 1/4 and 3/4 of an output pixel, both ways
static uint16_t reference(int x, int y, int height) {
  const int width = height * 224 / 96;
  const int x0 = (4 * x + 1) * 224 / (4 * width);
  const int x1 = (4 * x + 3) * 224 / (4 * width);
  const int y0 = (4 * y + 1) * 96 / (4 * height);
  const int y1 = (4 * y + 3) * 96 / (4 * height);
  return blend(native(source(x0, y0)), native(source(x1, y0)), native(source(x0, y1)), native(source(x1, y1)));
}

static void test_half_is_the_2x2_average(void) {
  open(1, 1);
  settle();
  fillLogo(1, 1);
  uint16_t out[112];
  for (int y = 0; y < 48; y++) {
    logo_zoom::shrink(pixels, palette, y, 48, out);
    for (int x = 0; x < 112; x++) {
      TEST_ASSERT_EQUAL_HEX16(blend(native(source(2 * x, 2 * y)), native(source(2 * x + 1, 2 * y)),
                                    native(source(2 * x, 2 * y + 1)), native(source(2 * x + 1, 2 * y + 1))), out[x]);
    }
  }
}

// every height the scroll steps pass: 48, 54 .. 96, nothing beside the line
static void test_shrink_matches_the_definition(void) {
  open(1, 1);
  settle();
  fillLogo(1, 2);
  for (int height = 48; height <= 96; height += 6) {
    const int width = height * 224 / 96;
    for (int y = 0; y < height; y++) {
      uint16_t out[1 + 224 + 1];
      memset(out, 0x5a, sizeof(out));
      logo_zoom::shrink(pixels, palette, y, height, out + 1);
      for (int x = 0; x < width; x++) {
        TEST_ASSERT_EQUAL_HEX16(reference(x, y, height), out[1 + x]);
      }
      TEST_ASSERT_EQUAL_HEX16(0x5a5a, out[0]);
      TEST_ASSERT_EQUAL_HEX16(0x5a5a, out[1 + width]);
    }
  }
}

// at rest the selected logo is shown pixel by pixel
static void test_selected_is_exact(void) {
  open(1, 1);
  settle();
  fillLogo(1, 3);
  frame();
  for (int y = 0; y < 96; y++) {
    for (int x = 0; x < 224; x++) {
      TEST_ASSERT_EQUAL_HEX16(palette[source(x, y)], screen[TOP + y][x]);
    }
  }
}

int main(int, char **) {
  UNITY_BEGIN();
  runZoomTests();
  RUN_TEST(test_half_is_the_2x2_average);
  RUN_TEST(test_shrink_matches_the_definition);
  RUN_TEST(test_selected_is_exact);
  return UNITY_END();
}
