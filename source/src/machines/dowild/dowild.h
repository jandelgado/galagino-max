#ifndef DOWILD_H
#define DOWILD_H

#include "../docastle/docastle.h"
#include "dowild_logo.h"
#include "dowild_arena_plan.h"

// Mr. Do's Wild Ride (Universal 1984), MAME universal/docastle.cpp, set dowild:
// Mr. Do's Castle board with the dorunrun address maps, tile pens 0-7 over
// sprites, ROT0 screen 240x192. FIRE and START (BUTTON2) both speed up.
class dowild : public docastle {
public:
  dowild();

  uint8_t machineType() override { return MCH_DOWILD; }
  static const Logo &logo(void) { return dowild_logo; }
#ifdef LED_PIN
  static const CRGB MENU_LEDS[NUM_LEDS];
  void gameLeds(CRGB *leds) override;
#endif
};

#endif
