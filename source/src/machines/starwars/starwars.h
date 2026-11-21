#ifndef STARWARS_H
#define STARWARS_H

#include "starwars_board.h"
#include "starwars_logo.h"

// Atari Star Wars, MAME starwars (set 1), atari/starwars.cpp. Board:
// starwars_board.h. Main ROM 0x6000-0x7fff banked (outlatch Q4), 0x8000-0xffff
// fixed; sound ROM 16 KB, mirrored at 0xc000.
class starwars : public starwarsBoard {
  // ROM assets, unpacked into the Arena in the ctor
  Asset<unsigned char, COMPRESSED> starwars_rom;
  Asset<unsigned char, COMPRESSED> starwars_vrom;
  Asset<unsigned char, COMPRESSED> starwars_srom;
  Asset<unsigned short, COMPRESSED> starwars_mproms;

public:
  starwars();
  uint8_t machineType() override { return MCH_STARWARS; }
  void reset() override;
  static const Logo &logo() { return starwars_logo; }
#ifdef LED_PIN
  static const CRGB MENU_LEDS[NUM_LEDS];
  void gameLeds(CRGB *leds) override;
#endif

protected:
  void map_main_rom(bool bank) override;

private:
  const uint8_t *rom = nullptr;
};

#endif
