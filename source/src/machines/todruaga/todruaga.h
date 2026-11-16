#ifndef TODRUAGA_H
#define TODRUAGA_H

// The Tower of Druaga (Namco 1984) on the Super Pac-Man board
// (namcoSuperPacBoard; MAME mappy.cpp: todruaga = digdug2 + gfx_todruaga).
// Differences vs mappy:
//  - main ROM 32 KB at 0x8000-0xFFFF (mappy: 24 KB at 0xA000)
//  - namcoio #1 (0x4810) is a 56XX: dipmux at mode 9, checksum boot check
//    at mode 8; the 58XX on namcoio #0 counts credits and reads inputs
//  - 64 sprite color groups (lookup PROM td1-7.5k, 0x400 bytes)
//  - 4-way stick + button (mappy: right/left only)

#include "../namcosuperpac/namco_superpac_board.h"
#include "todruaga_rom_main.h"
#include "todruaga_rom_sub.h"
#include "todruaga_tilemap.h"
#include "todruaga_spritemap.h"
#include "todruaga_cmap.h"
#include "todruaga_wavetable.h"
#include "todruaga_dipswitches.h"
#include "todruaga_logo.h"

class todruaga : public namcoSuperPacBoard {
public:
  todruaga();

  uint8_t machineType() override { return MCH_TODRUAGA; }
  static const Logo &logo(void) { return todruaga_logo; }
};

#endif
