#ifndef MRGOEMON_H
#define MRGOEMON_H

#include "../gberet/gberet.h"
#include "mrgoemon_arena_plan.h"

// Mr. Goemon (Konami 1986): gberet board, f800-ffff banked ROM window.
class mrgoemon : public gberet {
public:
  mrgoemon();

  uint8_t machineType() override { return MCH_MRGOEMON; }
  static const Logo &logo(void);

#ifdef LED_PIN
  static const CRGB MENU_LEDS[NUM_LEDS];
  void gameLeds(CRGB *leds) override;
#endif

  void reset() override;
  void start() override;

protected:
  void ioWrite(unsigned short Addr, unsigned char Value) override;

private:
  static const uint16_t BANK_WINDOW = 0xf800;  // 2 KB, two map pages

  // ROM offset of the f800 window: 0xc000 + bank * 0x800
  uint16_t bank_base = 0xc000;
  void mapBank();
};

#endif
