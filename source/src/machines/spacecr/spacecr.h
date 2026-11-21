#ifndef SPACECR_H
#define SPACECR_H

#include "../elevator/elevator.h"

// Space Cruiser (Taito 1981), MAME taito/taitosj.cpp, set spacecr: nomcu
// board of elevatorb, 8 KB bank 1 ROM (6000-7fff), protection read at
// d48b. Player 1 on IN0 (2-way, BUTTON1 fire, BUTTON2 continue). ROT90
// screen.
class spacecr : public elevator {
public:
  spacecr();

  uint8_t machineType() override { return MCH_SPACECR; }
  void reset() override;
  static const Logo &logo(void);
#ifdef LED_PIN
  static const CRGB MENU_LEDS[NUM_LEDS];
  void gameLeds(CRGB *leds) override;
#endif

protected:
  unsigned char ioRead(unsigned short Addr) override;
  uint8_t in0(void) override;
  uint8_t in3(void) override;

private:
  uint8_t protection = 0;   // d48b, toggled per read
};

#endif
