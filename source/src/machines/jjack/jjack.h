#ifndef JJACK_H
#define JJACK_H

#include "../docastle/docastle.h"
#include "jjack_logo.h"
#include "jjack_arena_plan.h"

// Jumping Jack (Universal 1984), MAME universal/docastle.cpp, set jjack:
// Mr. Do's Castle board with the dorunrun address maps, tile pens 0-7 over
// sprites, ROT270 screen 240x192. BUTTON2 does the same as BUTTON1.
class jjack : public docastle {
public:
  jjack();

  uint8_t machineType() override { return MCH_JJACK; }
  static const Logo &logo(void) { return jjack_logo; }
#ifdef LED_PIN
  static const CRGB MENU_LEDS[NUM_LEDS];
  void gameLeds(CRGB *leds) override;
#endif
};

#endif
