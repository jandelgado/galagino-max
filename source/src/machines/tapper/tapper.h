#ifndef TAPPER_H
#define TAPPER_H

#include "../mcr/mcr_91490.h"
#include "tapper_dipswitches.h"
#include "tapper_logo.h"
#include "tapper_arena_plan.h"

// Tapper (Bally Midway 1983, Budweiser 1/12/84), MAME midway/mcr.cpp:
// MCR 91490 CPU board, 91464 sprite board, Super Sound I/O board (see
// mcr/mcr_91490.h). Same boards as dotron, without its aim and dial.
class tapper : public mcr91490 {
protected:
  tapper_rom_asset tapper_rom;
  tapper_snd_rom_asset tapper_snd_rom;
  tapper_tilemap_asset tapper_tilemap;
  tapper_spritemap_asset tapper_spritemap;

public:
  tapper();

  uint8_t machineType() override { return MCH_TAPPER; }

  void reset() override;
  static const Logo &logo(void) { return tapper_logo; }
#ifdef LED_PIN
  static const CRGB MENU_LEDS[NUM_LEDS];
  void gameLeds(CRGB *leds) override;
#endif

private:
  static const Layout LAYOUT;
  static const Video VIDEO;

  uint8_t read_input(uint8_t n) override;
};

#endif
