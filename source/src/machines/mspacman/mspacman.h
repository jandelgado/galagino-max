#ifndef MSPACMAN_H
#define MSPACMAN_H

// Ms. Pac-Man from MAME's bootleg set mspacmab: flat program ROM, all plain
// memory in pacman's map.
//   0x0000-0x3fff: boot1-boot4
//   0x8000-0x9fff: boot5-boot6
//   0xa000-0xbfff: nothing (reads 0xff)
// Not the original set: its decode latch swaps ROMs on trap addresses, and a
// page with a trap cannot be mapped.
#include "../pacman/pacman.h"
#include "mspacman_logo.h"

class mspacman : public pacman
{
protected:
  // ROM assets, unpacked into the Arena on first data()
  Asset<unsigned char, COMPRESSED> mspacman_rom;
  Asset<uint32_t[16], COMPRESSED> mspacman_sprites;
  Asset<unsigned short[8], COMPRESSED> mspacman_tilemap;
public:
  mspacman();

  uint8_t machineType() override { return MCH_MSPACMAN; }
  void start(void) override;
  static const Logo &logo(void);

protected:
  const unsigned short *tileRom(unsigned short addr) override;
  const uint32_t  *spriteRom(unsigned char code) override;
};

#endif
