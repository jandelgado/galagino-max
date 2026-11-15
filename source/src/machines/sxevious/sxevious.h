#ifndef SXEVIOUS_H
#define SXEVIOUS_H

#include "../xevious/xevious.h"

// Super Xevious (Namco 1984): xevious board, own main and sub CPU ROMs.
// Every other asset is shared with xevious (MAME galaga.cpp, CRCs).
class sxevious : public xevious {
public:
  sxevious();

  uint8_t machineType() override { return MCH_SXEVIOUS; }
  static const Logo &logo(void);

#ifdef LED_PIN
  static const CRGB MENU_LEDS[NUM_LEDS];
  void gameLeds(CRGB *leds) override { ledShow(leds, MENU_LEDS); }
#endif
};

#endif
