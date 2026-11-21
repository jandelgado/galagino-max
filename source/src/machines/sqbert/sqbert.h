#ifndef SQBERT_H
#define SQBERT_H

#include "../qbert/qbert.h"
#include "sqbert_logo.h"

// Faster, Harder, More Challenging Q*bert (Mylstar 1983 prototype), MAME
// gottlieb/gottlieb.cpp set sqbert: the qbert machine, inputs and DSW, own main
// and graphics ROMs (sound ROMs as qbert).
class sqbert : public qbert {
public:
  sqbert();
  uint8_t machineType() override { return MCH_SQBERT; }
  static const Logo &logo(void) { return sqbert_logo; }
#ifdef LED_PIN
  static const CRGB MENU_LEDS[NUM_LEDS];
  void gameLeds(CRGB *leds) override;
#endif

private:
  static const Board BOARD;
};

#endif
