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

// Effect state of a running machine: starts at 0 with each game
struct LedState {
  uint8_t tick;   // frames since the last step
  uint8_t step;   // position of the dot
  uint8_t frame;  // blink counter
};

// all LEDs `color` while `on`, else the menu colors
__attribute__((noinline)) inline void ledSolidIf(CRGB *leds, bool on, CRGB color,
                                                 const CRGB *menu) {
  if (on) {
    fill_solid(leds, NUM_LEDS, color);
    return;
  }
  ledShow(leds, menu);
}

// all LEDs blink `color` while `on`, else the menu colors
__attribute__((noinline)) inline void ledBlinkIf(CRGB *leds, LedState &s, bool on, CRGB color,
                                                 const CRGB *menu) {
  static const uint8_t BLINK = 4;  // frames per phase
  if (!on) {
    ledShow(leds, menu);
    return;
  }
  s.frame++;
  fill_solid(leds, NUM_LEDS, (s.frame & BLINK) ? color : CRGB(LED_BLACK));
}

// How ledDot's dot moves, one LED per step
enum class LedPath : uint8_t {
  BOUNCE,      // 0 1 .. 6 5 .. 1, "knight rider"
  WRAP,        // 0 1 .. 6, 0 1 ..
  WRAP_TRAIL,  // as WRAP, the LED behind the dot in the trail color
};

// A dot over a background, e.g. yellow bouncing over blue:
// {5, LedPath::BOUNCE, LED_YELLOW, LED_BLACK, {LED_BLUE, ... 7 x}}
struct LedDotFx {
  uint8_t period;  // frames per step
  LedPath path;
  CRGB dot;
  CRGB trail;  // WRAP_TRAIL only
  CRGB background[NUM_LEDS];
};

// Draws the next step every fx.period frames; the LEDs keep their colors
// in between.
__attribute__((noinline)) inline void ledDot(CRGB *leds, LedState &s, const LedDotFx &fx) {
  if (++s.tick < fx.period) {
    return;
  }
  s.tick = 0;

  const uint8_t steps = fx.path == LedPath::BOUNCE ? 2 * NUM_LEDS - 2 : NUM_LEDS;
  const uint8_t pos = s.step < NUM_LEDS ? s.step : steps - s.step;
  ledShow(leds, fx.background);
  if (fx.path == LedPath::WRAP_TRAIL) {
    leds[(pos + NUM_LEDS - 1) % NUM_LEDS] = fx.trail;
  }
  leds[pos] = fx.dot;
  s.step = (s.step + 1) % steps;
}

#endif

#endif
