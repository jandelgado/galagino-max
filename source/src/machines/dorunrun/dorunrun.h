#ifndef DORUNRUN_H
#define DORUNRUN_H

#include "../docastle/docastle.h"
#include "dorunrun_logo.h"
#include "dorunrun_arena_plan.h"

// Do! Run Run (Universal 1984), MAME universal/docastle.cpp, set dorunrun:
// Mr. Do's Castle board with the dorunrun address maps, tile pens 0-7 over
// sprites, ROT0 screen 240x192. FIRE throws the power ball.
class dorunrun : public docastle {
public:
  dorunrun();

  uint8_t machineType() override { return MCH_DORUNRUN; }
  static const Logo &logo(void) { return dorunrun_logo; }
#ifdef LED_PIN
  static const CRGB MENU_LEDS[NUM_LEDS];
  void gameLeds(CRGB *leds) override;
#endif
};

#endif
