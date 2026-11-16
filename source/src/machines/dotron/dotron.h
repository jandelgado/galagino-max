#ifndef DOTRON_H
#define DOTRON_H

#include "../mcr/mcr_91490.h"
#include "dotron_aim.h"
#include "dotron_dipswitches.h"
#include "dotron_logo.h"

// Discs of Tron (Bally Midway 1983, upright 10/4/83), MAME midway/mcr.cpp:
// MCR 91490 CPU board, 91464 sprite board, Super Sound I/O board (see
// mcr/mcr_91490.h). ORIENTATION_FLIP_X: shown mirrored, all graphics
// stored mirrored.
class dotron : public mcr91490 {
protected:
  Asset<unsigned char, COMPRESSED> dotron_rom;
  Asset<unsigned char, COMPRESSED> dotron_snd_rom;
  Asset<uint32_t[8], COMPRESSED> dotron_tilemap;
  Asset<uint32_t[32], COMPRESSED> dotron_spritemap;

public:
  dotron();

  uint8_t machineType() override { return MCH_DOTRON; }

  void reset() override;
  static const Logo &logo(void) { return dotron_logo; }
#ifdef LED_PIN
  static const CRGB MENU_LEDS[NUM_LEDS];
  void gameLeds(CRGB *leds) override;
#endif

private:
  static const Layout LAYOUT;
  static const Video VIDEO;

  uint8_t read_input(uint8_t n) override;
  void update_controls() override;

  DotronAim aim;
  uint8_t dial = 0;  // IP1 dial counter, 7 bit
};

#endif
