#ifndef MSPACMAN_H
#define MSPACMAN_H

// Ms. Pac-Man CPU address map con decode switching (come MAME):
//   decode=true  (Ms.Pac-Man mode):
//     0x0000-0x3FFF: mspacman_pacrom (Pac-Man ROMs con 40 patch)
//     0x8000-0x9FFF: mspacman_auxrom (extension ROM Ms.Pac-Man)
//     0xA000-0xBFFF: mirror di mspacman_pacrom[0x2000-0x3FFF]
//   decode=false (Pac-Man mode):
//     0x0000-0x3FFF: pacman_rom (ROM originale non patchata)
//     0x8000-0xBFFF: mirror di pacman_rom[addr & 0x3FFF]
//
//   ENABLE  trap (decode=true):  lettura/scrittura 0x3FF8-0x3FFF
//   DISABLE trap (decode=false): lettura/scrittura
//     0x0038-0x003F, 0x03B0-0x03B7, 0x1600-0x1607,
//     0x2120-0x2127, 0x3FF0-0x3FF7, 0x8000-0x8007, 0x97F0-0x97F7
#include "../pacman/pacman.h"
#include "mspacman_logo.h"

class mspacman : public pacman
{
protected:
  // ROM assets, unpacked into the Arena on first data()
  Asset<unsigned char, COMPRESSED> mspacman_auxrom;
  Asset<unsigned char, COMPRESSED> mspacman_pacrom;
  Asset<uint32_t[16], COMPRESSED> mspacman_sprites;
  Asset<unsigned short[8], COMPRESSED> mspacman_tilemap;
public:
  mspacman();

  uint8_t machineType() override { return MCH_MSPACMAN; }
  void reset() override;
  void start(void) override;
  static const Logo &logo(void);

protected:
  unsigned char ioRead(unsigned short Addr) override;
  void ioWrite(unsigned short Addr, unsigned char Value) override;

  const unsigned short *tileRom(unsigned short addr) override;
  const uint32_t  *spriteRom(unsigned char code) override;

private:
  void setDecode(bool on);
  void mapModes();
  Z80Map msMap;  // Ms. Pac-Man mode; pacman's `map` is Pac-Man mode

  bool decode; // true = Ms. Pac-Man mode, false = original Pac-Man mode

  // Cached: hot path reads these per access; data() checks the cache on every call.
  // pacman_rom uses the inherited rom_ptr.
  const unsigned char *pacrom_ptr = nullptr;
  const unsigned char *auxrom_ptr = nullptr;
};

#endif
