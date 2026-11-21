#ifndef BIOATACK_H
#define BIOATACK_H

#include "../elevator/elevator.h"

// Bio Attack (Taito 1983), MAME taito/taitosj.cpp, set bioatack: nomcu
// board of elevatorb, no protection. Player 1 on IN0 (8-way, BUTTON1 =
// elevator's default IN0), coins active high. ROT270 screen.
class bioatack : public elevator {
public:
  bioatack();

  uint8_t machineType() override { return MCH_BIOATACK; }
  static const Logo &logo(void);
#ifdef LED_PIN
  static const CRGB MENU_LEDS[NUM_LEDS];
  void gameLeds(CRGB *leds) override;
#endif

protected:
  uint8_t in2(void) override;
  uint8_t in3(void) override;
};

#endif
