#ifndef DIGDUG2_H
#define DIGDUG2_H

// Dig Dug II (Namco 1985) on the Super Pac-Man board (namcoSuperPacBoard),
// same board as todruaga (MAME mappy.cpp). Differences vs todruaga:
//  - 256 sprite codes (2x 16 KB ROM), 16 sprite color groups
//  - DSW0 bit0 = BUTTON2 (jackhammer), driven by START or B/Y/R1
//  - no watchdog (MAME init_digdug2 nops the write to 0x8000)
// Motos runs on it with its own graphics and a 56XX as chip 0.

#include "../namcosuperpac/namco_superpac_board.h"
#include "digdug2_rom_main.h"
#include "digdug2_rom_sub.h"
#include "digdug2_tilemap.h"
#include "digdug2_spritemap.h"
#include "digdug2_cmap.h"
#include "digdug2_wavetable.h"
#include "digdug2_dipswitches.h"
#include "digdug2_logo.h"

class digdug2 : public namcoSuperPacBoard {
public:
  digdug2();

  uint8_t machineType() override { return MCH_DIGDUG2; }
  static const Logo &logo(void) { return digdug2_logo; }

#ifdef LED_PIN
  static const CRGB MENU_LEDS[NUM_LEDS];
  void gameLeds(CRGB *leds) override;
#endif

protected:
  // ROMs, graphics and chip 0 of a game on this board (motos)
  struct Game {
    AssetRef<unsigned char> romMain;
    AssetRef<unsigned char> romSub;
    AssetRef<unsigned short[8]> tilemap;
    AssetRef<uint32_t[32]> sprites;
    AssetRef<unsigned short[16]> colormapSprites;
    const unsigned short (*cmapTiles)[4];
    const unsigned short (*cmapPrio)[4];
    const signed char (*wavetable)[32];
    IoChip chip0;   // 58XX on Dig Dug II, 56XX on Motos
  };
  explicit digdug2(const Game &g);

  // DSW0 bit 0 = BUTTON2, the drill
  uint8_t dipPort(uint8_t port) override;

  // set by dipPort() when BUTTON2 is pressed, read by gameLeds()
  unsigned char drill_active = 0;
};

#endif
