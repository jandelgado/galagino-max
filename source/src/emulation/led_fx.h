#ifndef LED_FX_H
#define LED_FX_H

// The LED strip's colors as the machines set them: menu tables and the
// effects several games share. Helpers are noinline: one copy for all games
// (inline only so the header needs no .cpp in the host tests).

#include "../config.h"

#ifdef LED_PIN
#include <stdint.h>
#include <string.h>
#include "../hal/led_color.h"

#define NUM_LEDS  7

#define LED_BLACK    CRGB::Black
#define LED_RED      CRGB::Red
#define LED_GREEN    CRGB::Green
#define LED_BLUE     CRGB::Blue
#define LED_YELLOW   CRGB::Yellow
#define LED_MAGENTA  CRGB::Magenta
#define LED_CYAN     CRGB::Cyan
#define LED_WHITE    CRGB::White

// all LEDs off: menu colors of a machine without its own
static constexpr CRGB LED_OFF[NUM_LEDS] = {};

__attribute__((noinline)) inline void ledShow(CRGB *leds, const CRGB *colors) {
  memcpy(leds, colors, NUM_LEDS * sizeof(CRGB));
}

#endif

#endif
