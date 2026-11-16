#ifndef MAPPY_H
#define MAPPY_H

// Mappy (Namco 1983) on the Super Pac-Man board (namcoSuperPacBoard):
// 2x Namco 58XX, main ROM 24 KB at 0xA000, 2-way stick, 16 sprite color
// groups. MAME: namco/mappy.cpp, rotated gfx ROT90
// (romconv/romconv/games/namco/mappy.py).

#include "../namcosuperpac/namco_superpac_board.h"
#include "mappy_rom_main.h"
#include "mappy_rom_sub.h"
#include "mappy_tilemap.h"
#include "mappy_spritemap.h"
#include "mappy_cmap.h"
#include "mappy_wavetable.h"
#include "mappy_dipswitches.h"
#include "mappy_logo.h"

class mappy : public namcoSuperPacBoard {
public:
  mappy();

  uint8_t machineType() override { return MCH_MAPPY; }
  static const Logo &logo(void) { return mappy_logo; }
};

#endif
