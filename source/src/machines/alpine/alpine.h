#ifndef ALPINE_H
#define ALPINE_H

#include "../elevator/elevator.h"

// Alpine Ski (Taito 1982), MAME taito/taitosj.cpp, set alpine: nomcu
// board of elevatorb with a protection PAL: a d50f write latches a value
// the game reads back in IN2 (d40b) b1-4. Player 1 on IN1, coins active
// high. ROT270 screen. 2-way stick, FIRE = "Fast".
class alpine : public elevator {
public:
  alpine();

  uint8_t machineType() override { return MCH_ALPINE; }
  static const Logo &logo(void);
#ifdef LED_PIN
  static const CRGB MENU_LEDS[NUM_LEDS];
  void gameLeds(CRGB *leds) override;
#endif

protected:
  uint8_t in0(void) override;
  uint8_t in1(void) override;
  uint8_t in2(void) override;
  uint8_t in3(void) override;
  void wrProtection(uint8_t Value) override;

private:
  uint8_t protection = 0;   // IN2 b1-4
};

#endif
