// Menu scrolling and the remote build's menu attract. The highlight is found
// by color, see menu_host.h.
#include "../menu_host.h"

// highlighted logo seen in the last frame()
static int shown_idx;
static int shown_first;  // first and last screen line
static int shown_last;

// one screen: input, then 36 strips, scanned for the highlight color
static void frame() {
  hal::host::advanceMicros(33000);
  menu->prepare_frame();
  shown_idx = -1;
  shown_first = -1;
  shown_last = -1;
  for(short row = 0; row < 36; row++) {
    menu->render_row(row);
    for(int y = 0; y < 8; y++) {
      for(int x = 0; x < 224; x++) {
        const uint16_t px = frame_buffer[y * 224 + x];
        // greys set red or green bits
        if(px == 0 || (px & 0xe0ff)) { continue; }
        const int idx = (px >> 8) - 2;
        TEST_ASSERT_TRUE_MESSAGE(shown_idx == -1 || shown_idx == idx, "one highlight");
        shown_idx = idx;
        if(shown_first < 0) { shown_first = row * 8 + y; }
        shown_last = row * 8 + y;
      }
    }
  }
}

static void assertFullyShown(int idx) {
  TEST_ASSERT_EQUAL_INT(idx, shown_idx);
  // line 0 may hide under the attract countdown bar
  TEST_ASSERT_TRUE_MESSAGE(shown_first >= 0 && shown_last - shown_first >= 94, "whole logo on screen");
}

static void assertCentred(int idx) {
  assertFullyShown(idx);
  TEST_ASSERT_EQUAL_INT(96, shown_first);
}

static void settle() {
  for(int i = 0; i < 16; i++) { frame(); }
}

// UP/DOWN faster than the scroll: the highlight never leaves the screen
static void test_fast_navigation_keeps_highlight_on_screen(void) {
  open(1, 1);
  settle();
  assertCentred(1);

  int sel = 1;
  for(int n = 0; n < 30; n++) {
    keys = BUTTON_DOWN;
    frame();
    sel = (sel + 1) % COUNT;
    assertFullyShown(sel);
    keys = 0;
    frame();
    assertFullyShown(sel);
  }
  for(int n = 0; n < 15; n++) {
    keys = BUTTON_UP;
    frame();
    sel = (sel + COUNT - 1) % COUNT;
    assertFullyShown(sel);
    keys = 0;
    frame();
    assertFullyShown(sel);
  }
  settle();
  assertCentred(sel);
}

// first -> UP wraps to the last, DOWN wraps back
static void test_wrap_both_ways(void) {
  open(0, 0);
  settle();
  assertCentred(0);

  keys = BUTTON_UP;
  frame();
  keys = 0;
  settle();
  assertCentred(COUNT - 1);

  keys = BUTTON_DOWN;
  frame();
  keys = 0;
  settle();
  assertCentred(0);
}

// MANY machines: the wrap shows the logos above index 127
static void test_wrap_many_machines(void) {
  open(0, 0, MANY);
  frame();
  keys = BUTTON_UP;
  frame();
  keys = BUTTON_FIRE;
  frame();
  TEST_ASSERT_EQUAL_INT(MANY - 1, menu->selected());

  open(MANY - 1, MANY - 1, MANY);
  frame();
  keys = BUTTON_DOWN;
  frame();
  keys = BUTTON_FIRE;
  frame();
  TEST_ASSERT_EQUAL_INT(0, menu->selected());
}

// one logo: 8 screens
static void test_scroll_one_logo(void) {
  open(1, 1);
  settle();
  keys = BUTTON_DOWN;
  for(int n = 0; n < 7; n++) {
    frame();
    keys = 0;
    TEST_ASSERT_NOT_EQUAL(96, shown_first);
  }
  frame();
  assertCentred(2);
}

// game attract timeout preselects an uncached game: the menu shows the one
// the attract starts
static void test_preselect_skips_uncached(void) {
  uncached[5] = true;
  uncached[6] = true;
  open(4, 5);
  frame();
  assertFullyShown(7);
  settle();
  assertCentred(7);
}

// highlight left on an uncached game: attract moves it on, starts the game
// once centred
static void test_attract_scrolls_to_cached_game_first(void) {
  uncached[3] = true;
  open(2, 2);
  settle();
  keys = BUTTON_DOWN;
  frame();
  keys = 0;
  settle();
  assertCentred(3);

  hal::host::advanceMicros((uint64_t)MASTER_ATTRACT_MENU_TIMEOUT * 1000);
  int frames = 0;
  while(menu->selected() == Menu::NONE) {
    TEST_ASSERT_TRUE(++frames < 20);
    frame();
  }
  TEST_ASSERT_EQUAL_INT(4, menu->selected());
  assertCentred(4);
  TEST_ASSERT_TRUE(frames > 1);
}

static void test_attract_starts_cached_game_at_once(void) {
  open(2, 2);
  settle();
  hal::host::advanceMicros((uint64_t)MASTER_ATTRACT_MENU_TIMEOUT * 1000);
  frame();
  TEST_ASSERT_EQUAL_INT(2, menu->selected());
}

int main(int, char **) {
  UNITY_BEGIN();
  RUN_TEST(test_fast_navigation_keeps_highlight_on_screen);
  RUN_TEST(test_wrap_both_ways);
  RUN_TEST(test_wrap_many_machines);
  RUN_TEST(test_scroll_one_logo);
  RUN_TEST(test_preselect_skips_uncached);
  RUN_TEST(test_attract_scrolls_to_cached_game_first);
  RUN_TEST(test_attract_starts_cached_game_at_once);
  return UNITY_END();
}
