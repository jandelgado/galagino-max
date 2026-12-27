// MENU_FOCUS: placement, 2x upscaling and logo loading of the 640x480 menu
#include <stdlib.h>
#define MENU_FOCUS
#define HAL_VIDEO_NATIVE 1
#define ASSETS_REMOTE
#include <atomic>
#define private public
#include "../../src/machines/menu/menu.h"
#undef private
#include "../menu_host.h"
#include "../../src/machines/menu/logo_zoom.cpp"

static const int WIDTH = 2 * 224 + 16;
static uint16_t screen[480][WIDTH];

// the video core's part of a frame
static void draw() {
  hal::host::advanceMicros(16667);
  menu->prepare_frame();
  TEST_ASSERT_EQUAL_INT(WIDTH, menu->renderWidth());
  for (short row = 0; row < 60; row++) {
    memset(frame_buffer, 0, menu->renderBuffer());
    menu->render_row(row);
    memcpy(screen[row * 8], frame_buffer, menu->renderBuffer());
  }
}

static void frame() {
  draw();
  menu->run_frame();
}

static void settle() {
  for (int i = 0; i < 16; i++) {
    frame();
  }
}

static void press(unsigned int key) {
  keys = key;
  frame();
  keys = 0;
}

// lit pixels of a line and whether they are centred; line 0 may show the bar
static int litWidth(int y) {
  int first = -1;
  int last = -1;
  for (int x = 0; x < WIDTH; x++) {
    if (screen[y][x]) {
      first = first < 0 ? x : first;
      last = x;
    }
  }
  if (first < 0) {
    return 0;
  }
  TEST_ASSERT_EQUAL_INT(first, WIDTH - 1 - last);
  return last - first + 1;
}

static bool highlighted(int y, int idx) { return screen[y][WIDTH / 2] == logoColor(idx); }

static void assertCentred(int idx) {
  for (int y = 1; y < 480; y++) {
    const bool centre = y >= 144 && y < 336;
    TEST_ASSERT_EQUAL_INT(centre ? 448 : 224, litWidth(y));
    TEST_ASSERT_EQUAL(centre, highlighted(y, idx));
  }
}

static void test_place_covers_the_screen(void) {
  for (int scrolled = 0; scrolled < 96; scrolled++) {
    logo_zoom::Place prev = logo_zoom::place(0, scrolled);
    TEST_ASSERT_TRUE(prev.rel >= -2);
    for (int y = 1; y < 480; y++) {
      const logo_zoom::Place at = logo_zoom::place(y, scrolled);
      if (at.rel == prev.rel) {
        TEST_ASSERT_EQUAL_INT(prev.line + 1, at.line);
        TEST_ASSERT_EQUAL_INT(prev.height, at.height);
      } else {
        TEST_ASSERT_EQUAL_INT(prev.rel + 1, at.rel);
        TEST_ASSERT_EQUAL_INT(prev.height - 1, prev.line);
        TEST_ASSERT_EQUAL_INT(0, at.line);
      }
      prev = at;
    }
    TEST_ASSERT_TRUE(prev.rel <= 3);
  }
}

// a whole step ends where the next logo's rest position starts
static void test_place_step_is_continuous(void) {
  for (int y = 0; y < 480; y++) {
    const logo_zoom::Place end = logo_zoom::place(y, 96);
    const logo_zoom::Place next = logo_zoom::place(y, 0);
    if (end.height == 0) {
      continue;
    }
    TEST_ASSERT_EQUAL_INT(next.rel + 1, end.rel);
    TEST_ASSERT_EQUAL_INT(next.line, end.line);
    TEST_ASSERT_EQUAL_INT(next.height, end.height);
  }
}

static uint8_t pixels[224 * 96 / 2 + 1];
static uint16_t palette[16];

static int source(int x, int y) {
  x = x < 0 ? 0 : x > 223 ? 223 : x;
  y = y < 0 ? 0 : y > 95 ? 95 : y;
  return Logo::colorIndex(pixels, y * 224 + x);
}
static int native(int c) { return (palette[c] << 8 | palette[c] >> 8) & 0xffff; }
static int luma(int c) {
  const int n = native(c);
  return (77 * ((n >> 11) * 2) + 150 * (n >> 5 & 63) + 29 * ((n & 31) * 2)) >> 8;
}
// (2 * own + p + q) / 4 per channel, rounded
static uint16_t blend(int own, int p, int q) {
  int out = 0;
  const int shift[3] = {11, 5, 0};
  const int mask[3] = {31, 63, 31};
  for (int i = 0; i < 3; i++) {
    const int s = shift[i];
    out |= (2 * (own >> s & mask[i]) + (p >> s & mask[i]) + (q >> s & mask[i]) + 2) / 4 << s;
  }
  return (uint16_t)(out << 8 | out >> 8);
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
  return useSide ? blend(native(own), native(side), native(over)) : blend(native(own), native(own), native(across));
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

static void test_rest_shows_selected_at_2x(void) {
  open(1, 1);
  settle();
  assertCentred(1);
}

// the strips join the line pairs: the menu shows the definition's pixels
static void test_menu_shows_the_blend(void) {
  open(1, 1);
  settle();
  srand(2);
  for (int c = 0; c < 16; c++) {
    palette[c] = rand();
  }
  for (int i = 0; i < 224 * 96 / 2; i++) {
    pixels[i] = rand();
  }
  uint8_t *slot = (uint8_t *)menu->logoBuffer(logos[1]);
  memcpy(slot, palette, sizeof(palette));
  memcpy(slot + sizeof(palette), pixels, 224 * 96 / 2);
  frame();
  for (int y = 0; y < 192; y++) {
    for (int x = 0; x < 448; x++) {
      TEST_ASSERT_EQUAL_HEX16(reference(x, y), screen[144 + y][8 + x]);
    }
  }
}

// 8 frames per logo, no gap on the way, the highlight never lost
static void test_scroll_one_logo(void) {
  open(1, 1);
  settle();
  keys = BUTTON_DOWN;
  for (int n = 0; n < 8; n++) {
    frame();
    keys = 0;
    int lit = 0;
    for (int y = 1; y < 480; y++) {
      TEST_ASSERT_TRUE(litWidth(y) >= 224);
      lit += highlighted(y, 2);
    }
    TEST_ASSERT_EQUAL_INT(96 + 12 * (n + 1), lit);
  }
  assertCentred(2);
}

static void test_wrap_and_fast_navigation(void) {
  open(0, 0);
  settle();
  press(BUTTON_UP);
  settle();
  assertCentred(COUNT - 1);
  for (int n = 0; n < 13; n++) {
    press(BUTTON_DOWN);
    frame();
  }
  settle();
  assertCentred(12 % COUNT);
}

// up to 5 logos: no repeats, black beyond the ends, UP on the first stays
static void test_few_machines_do_not_wrap(void) {
  open(0, 0, 3);
  settle();
  press(BUTTON_UP);
  settle();
  for (int y = 1; y < 480; y++) {
    TEST_ASSERT_EQUAL_INT(y < 144 ? 0 : y < 336 ? 448 : 224, litWidth(y));
  }
  TEST_ASSERT_TRUE(highlighted(200, 0));
  press(BUTTON_DOWN);
  press(0);
  press(BUTTON_DOWN);
  settle();
  for (int y = 1; y < 480; y++) {
    TEST_ASSERT_EQUAL_INT(y < 144 ? 224 : y < 336 ? 448 : 0, litWidth(y));
  }
  TEST_ASSERT_TRUE(highlighted(200, 2));
}

// the video core never waits and never shows an undecoded slot: without the
// emulation core the logos stay black, whatever it requests meanwhile
static void test_undecoded_logos_are_black(void) {
  open(1, 1);
  for (int n = 0; n < 40; n++) {
    keys = n % 2 ? BUTTON_DOWN : 0;
    draw();
    for (int y = 1; y < 480; y++) {
      TEST_ASSERT_EQUAL_INT(0, litWidth(y));
    }
  }
  keys = 0;
  settle();
  for (int y = 1; y < 480; y++) {
    TEST_ASSERT_TRUE(litWidth(y) >= 224);
  }
}

int main(int, char **) {
  UNITY_BEGIN();
  RUN_TEST(test_place_covers_the_screen);
  RUN_TEST(test_place_step_is_continuous);
  RUN_TEST(test_smooth_matches_the_definition);
  RUN_TEST(test_line_1x_is_exact);
  RUN_TEST(test_rest_shows_selected_at_2x);
  RUN_TEST(test_menu_shows_the_blend);
  RUN_TEST(test_scroll_one_logo);
  RUN_TEST(test_wrap_and_fast_navigation);
  RUN_TEST(test_few_machines_do_not_wrap);
  RUN_TEST(test_undecoded_logos_are_black);
  return UNITY_END();
}
