#include "../../catalog.h"
#ifdef GAME_MSPACMAN

#include "mspacman.h"
#include "mspacman_rom.h"
#include "mspacman_tilemap.h"
#include "mspacman_spritemap.h"

mspacman::mspacman()
  : mspacman_rom(mspacman_rom_blob),
    mspacman_sprites(mspacman_sprites_blob),
    mspacman_tilemap(mspacman_tilemap_blob) { }

// Not pacman::start(): that would unpack Pac-Man's ROM for nothing.
void mspacman::start(void) {
  static const uint16_t LOW_ROM_BYTES = 0x4000;  // boot1-boot4, then boot5-boot6

  // pacman's board, then the upper ROM at 0x8000 instead of a mirror
  const unsigned char *rom = mspacman_rom.data();
  mapBoard(rom);
  map.unmap(0xa000, 0xbfff);
  map.mapRead(0x8000, 0x9fff, rom + LOW_ROM_BYTES);

  // rule D7: no first unpack after the emulation task started
  tileRom(0);
  spriteRom(0);
}

const unsigned short *mspacman::tileRom(unsigned short addr) {
  return mspacman_tilemap[memory[addr]];
}

const uint32_t *mspacman::spriteRom(unsigned char code) {
  return mspacman_sprites[code];
}

const Logo &mspacman::logo(void) {
  return mspacman_logo;
}

#endif // GAME_MSPACMAN
