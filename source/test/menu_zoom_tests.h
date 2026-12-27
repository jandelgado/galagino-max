#ifndef MENU_ZOOM_TESTS_H
#define MENU_ZOOM_TESTS_H

// Tests of what MENU_FOCUS and MENU_FOCUS_HALF share: placement, scrolling,
// loading, NET marker. The suite defines the mode, then includes this file.
#include <stdlib.h>
#define ASSETS_REMOTE
#include <atomic>
#define private public
#include "../src/machines/menu/menu.h"
#undef private
#include "menu_host.h"
#include "../src/machines/menu/logo_zoom.cpp"

static constexpr logo_zoom::Layout LAYOUT = Menu::LAYOUT;
static const int WIDTH = Menu::ZOOM_WIDTH;
static const int LINES = LAYOUT.screen;
static const int SMALL_W = logo_zoom::width(LAYOUT.small);
static const int LARGE_W = logo_zoom::width(LAYOUT.large());
// lines of the centred logo
static const int TOP = (LINES - LAYOUT.large()) / 2;
static const int END = TOP + LAYOUT.large();
static uint16_t screen[LINES][WIDTH];

// the video core's part of a frame
static void draw() {
  hal::host::advanceMicros(16667);
  menu->prepare_frame();
  TEST_ASSERT_EQUAL_INT(WIDTH, menu->renderWidth());
  for (short row = 0; row < LINES / 8; row++) {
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
  for (int y = 1; y < LINES; y++) {
    const bool centre = y >= TOP && y < END;
    TEST_ASSERT_EQUAL_INT(centre ? LARGE_W : SMALL_W, litWidth(y));
    TEST_ASSERT_EQUAL(centre, highlighted(y, idx));
  }
}

static void test_place_covers_the_screen(void) {
  for (int scrolled = 0; scrolled < 96; scrolled++) {
    logo_zoom::Place prev = logo_zoom::place(LAYOUT, 0, scrolled);
    TEST_ASSERT_TRUE(prev.rel >= -2);
    for (int y = 1; y < LINES; y++) {
      const logo_zoom::Place at = logo_zoom::place(LAYOUT, y, scrolled);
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
  for (int y = 0; y < LINES; y++) {
    const logo_zoom::Place end = logo_zoom::place(LAYOUT, y, 96);
    const logo_zoom::Place next = logo_zoom::place(LAYOUT, y, 0);
    if (end.height == 0) {
      continue;
    }
    TEST_ASSERT_EQUAL_INT(next.rel + 1, end.rel);
    TEST_ASSERT_EQUAL_INT(next.line, end.line);
    TEST_ASSERT_EQUAL_INT(next.height, end.height);
  }
}

static void test_rest_shows_selected_large(void) {
  open(1, 1);
  settle();
  assertCentred(1);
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
    for (int y = 1; y < LINES; y++) {
      TEST_ASSERT_TRUE(litWidth(y) >= SMALL_W);
      lit += highlighted(y, 2);
    }
    TEST_ASSERT_EQUAL_INT(LAYOUT.small + LAYOUT.small * (n + 1) / 8, lit);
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
  for (int y = 1; y < LINES; y++) {
    TEST_ASSERT_EQUAL_INT(y < TOP ? 0 : y < END ? LARGE_W : SMALL_W, litWidth(y));
  }
  TEST_ASSERT_TRUE(highlighted(LINES / 2, 0));
  press(BUTTON_DOWN);
  press(0);
  press(BUTTON_DOWN);
  settle();
  for (int y = 1; y < LINES; y++) {
    TEST_ASSERT_EQUAL_INT(y < TOP ? SMALL_W : y < END ? LARGE_W : 0, litWidth(y));
  }
  TEST_ASSERT_TRUE(highlighted(LINES / 2, 2));
}

// the video core never waits and never shows an undecoded slot: without the
// emulation core the logos stay black, whatever it requests meanwhile
static void test_undecoded_logos_are_black(void) {
  open(1, 1);
  for (int n = 0; n < 40; n++) {
    keys = n % 2 ? BUTTON_DOWN : 0;
    draw();
    for (int y = 1; y < LINES; y++) {
      TEST_ASSERT_EQUAL_INT(0, litWidth(y));
    }
  }
  keys = 0;
  settle();
  for (int y = 1; y < LINES; y++) {
    TEST_ASSERT_TRUE(litWidth(y) >= SMALL_W);
  }
}

// box in the logo's bottom right corner, twice the size on a 2x logo
static void test_net_marker(void) {
  uncached[2] = true;
  open(1, 1);
  settle();
  for (int centred = 0; centred < 2; centred++) {
    int marked = 0;
    for (int y = 0; y < LINES; y++) {
      for (int x = 0; x < WIDTH; x++) {
        marked += screen[y][x] == HUD_DARKGRAY;
      }
    }
    const int scale = centred && LARGE_W > 224 ? 2 : 1;
    const int right = (WIDTH + (centred ? LARGE_W : SMALL_W)) / 2;
    const int bottom = centred ? END : END + LAYOUT.small;
    TEST_ASSERT_EQUAL_INT(NET_W * NET_H * scale * scale, marked);
    TEST_ASSERT_EQUAL_HEX16(HUD_DARKGRAY, screen[bottom - 2 * scale - 1][right - 2 * scale - 1]);
    press(BUTTON_DOWN);
    settle();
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
// average of four colors in byte swapped RGB565, rounded per channel
static uint16_t blend(int a, int b, int c, int d) {
  int out = 0;
  const int shift[3] = {11, 5, 0};
  const int mask[3] = {31, 63, 31};
  for (int i = 0; i < 3; i++) {
    const int s = shift[i];
    out |= ((a >> s & mask[i]) + (b >> s & mask[i]) + (c >> s & mask[i]) + (d >> s & mask[i]) + 2) / 4 << s;
  }
  return (uint16_t)(out << 8 | out >> 8);
}

// random palette and pixels in the slot of logo i, shown by the next frame
static void fillLogo(int i, int seed) {
  srand(seed);
  for (int c = 0; c < 16; c++) {
    palette[c] = rand();
  }
  for (int k = 0; k < 224 * 96 / 2; k++) {
    pixels[k] = rand();
  }
  uint8_t *slot = (uint8_t *)menu->logoBuffer(logos[i]);
  memcpy(slot, palette, sizeof(palette));
  memcpy(slot + sizeof(palette), pixels, 224 * 96 / 2);
}

static void runZoomTests() {
  RUN_TEST(test_place_covers_the_screen);
  RUN_TEST(test_place_step_is_continuous);
  RUN_TEST(test_rest_shows_selected_large);
  RUN_TEST(test_scroll_one_logo);
  RUN_TEST(test_wrap_and_fast_navigation);
  RUN_TEST(test_few_machines_do_not_wrap);
  RUN_TEST(test_undecoded_logos_are_black);
  RUN_TEST(test_net_marker);
}

#endif // MENU_ZOOM_TESTS_H
