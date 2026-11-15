#ifndef TEST_LED_TRACE_H
#define TEST_LED_TRACE_H

// Hashes of a machine's LED output: a change of the LED code must keep the
// colors of every frame. The test defines `keys` (Input::buttons_get) and
// boots the machine; gameHash() then runs it with LED output per frame.

#ifdef LED_PIN
#include <stdint.h>
#include "../src/machines/machineBase.h"

static uint32_t ledHash(uint32_t h, const CRGB *leds) {
  for (int i = 0; i < NUM_LEDS; i++) {
    for (int c = 0; c < 3; c++) {
      h = (h ^ leds[i].raw[c]) * 16777619u;
    }
  }
  return h;
}

static uint32_t menuHash(void (*menu)(CRGB *)) {
  CRGB leds[NUM_LEDS];
  menu(leds);
  return ledHash(2166136261u, leds);
}

// gameLeds after each frame: attract, coin, start, then play with a pseudo
// random stick and FIRE toggled every 16 frames
static uint32_t gameHash(machineBase *m, unsigned int &keys, int frames) {
  static const int COIN = 200, START = 300, PLAY = 400, PRESS = 10;
  static const unsigned int DIRS[4] = {BUTTON_UP, BUTTON_DOWN, BUTTON_LEFT, BUTTON_RIGHT};

  CRGB leds[NUM_LEDS] = {};
  uint32_t h = 2166136261u, seed = 7;
  for (int f = 0; f < frames; f++) {
    seed = seed * 1664525u + 1013904223u;
    keys = f >= COIN && f < COIN + PRESS ? BUTTON_COIN : 0;
    keys |= f >= START && f < START + PRESS ? BUTTON_START : 0;
    if (f >= PLAY) {
      keys |= DIRS[(seed >> 20) & 3];
      keys |= (f / 16) & 1 ? BUTTON_FIRE : 0;
    }
    m->run_frame();
    m->gameLeds(leds);
    h = ledHash(h, leds);
  }
  keys = 0;
  return h;
}

// Both hashes of a booted machine against the recorded ones
static void checkLeds(const char *name, machineBase *m, unsigned int &keys, void (*menu)(CRGB *),
                      uint32_t game, uint32_t menuColors) {
  static const int FRAMES = 1500;
  const uint32_t g = gameHash(m, keys, FRAMES), c = menuHash(menu);
  printf("%s leds: game 0x%08x menu 0x%08x\n", name, g, c);
#ifndef LED_RECORD  // -D LED_RECORD: print the hashes only
  TEST_ASSERT_EQUAL_HEX32(game, g);
  TEST_ASSERT_EQUAL_HEX32(menuColors, c);
#endif
}
#endif

#endif
