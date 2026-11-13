#include "../../catalog.h"
#ifdef GAME_MSPACMAN

#include "mspacman.h"
#include "../pacman/pacman_rom.h"
#include "mspacman_pacrom.h"
#include "mspacman_auxrom.h"
#include "mspacman_tilemap.h"
#include "mspacman_spritemap.h"

mspacman::mspacman()
  : mspacman_auxrom(mspacman_auxrom_blob),
    mspacman_pacrom(mspacman_pacrom_blob),
    mspacman_sprites(mspacman_sprites_blob),
    mspacman_tilemap(mspacman_tilemap_blob) { }

static inline bool mspacman_is_disable_trap(unsigned short Addr) {
  return (Addr >= 0x0038 && Addr <= 0x003F) ||
         (Addr >= 0x03B0 && Addr <= 0x03B7) ||
         (Addr >= 0x1600 && Addr <= 0x1607) ||
         (Addr >= 0x2120 && Addr <= 0x2127) ||
         (Addr >= 0x3FF0 && Addr <= 0x3FF7) ||
         (Addr >= 0x8000 && Addr <= 0x8007) ||
         (Addr >= 0x97F0 && Addr <= 0x97F7);
}

void mspacman::reset() {
  machineBase::reset();
  setDecode(false);
}

// pacman::start() caches pacman_rom, used in Pac-Man mode, and maps the board.
void mspacman::start(void) {
  pacman::start();
  pacrom_ptr = mspacman_pacrom.data();
  auxrom_ptr = mspacman_auxrom.data();
  mapModes();
  selectCpu(0, decode ? msMap : map);
}

void mspacman::setDecode(bool on) {
  decode = on;
  selectCpu(0, on ? msMap : map);
}

// One map per mode: `map` Pac-Man, `msMap` Ms. Pac-Man. An access to a trap
// must reach ioRead / ioWrite, so a 1 KB page with a trap that changes the
// mode stays unmapped; a trap into the mode that is already on does nothing.
//
//   Pac  0x3c00                                           (enable trap 0x3ff8)
//   Ms.  0x0000  0x1400  0x2000  0x3c00  0x8000  0x9400   (disable traps)
void mspacman::mapModes() {
  map.unmap(0x3c00, 0x3fff);

  // RAM as in Pac-Man mode, patched ROM and the extension ROM around the traps
  msMap = map;
  msMap.unmap(0x0000, 0x3fff);
  msMap.unmap(0x8000, 0x9fff);
  msMap.mapRead(0x0400, 0x13ff, pacrom_ptr + 0x0400);
  msMap.mapRead(0x1800, 0x1fff, pacrom_ptr + 0x1800);
  msMap.mapRead(0x2400, 0x3bff, pacrom_ptr + 0x2400);
  msMap.mapRead(0x8400, 0x93ff, auxrom_ptr + 0x0400);
  msMap.mapRead(0x9800, 0x9fff, auxrom_ptr + 0x1800);
  msMap.mapRead(0xa000, 0xbfff, pacrom_ptr + 0x2000);
}

// ROM pages with a trap, and the I/O at 0x5000 (pacman's)
unsigned char mspacman::ioRead(unsigned short Addr) {
  // ENABLE trap: lettura di 0x3FF8-0x3FFF attiva Ms.Pac-Man mode
  if(Addr >= 0x3FF8 && Addr <= 0x3FFF) {
    setDecode(true);
    return pacrom_ptr[Addr];
  }

  // DISABLE trap: lettura di alcune zone attiva Pac-Man mode
  if(mspacman_is_disable_trap(Addr)) {
    setDecode(false);
    return (Addr < 0x4000) ? rom_ptr[Addr] : rom_ptr[Addr & 0x3FFF];
  }

  // Lettura normale in base allo stato decode
  if(Addr < 0x4000)
    return decode ? pacrom_ptr[Addr] : rom_ptr[Addr];

  if(Addr >= 0x8000 && Addr < 0xA000)
    return decode ? auxrom_ptr[Addr - 0x8000] : rom_ptr[Addr & 0x3FFF];

  return pacman::ioRead(Addr);
}

void mspacman::ioWrite(unsigned short Addr, unsigned char Value) {
  // ENABLE trap
  if(Addr >= 0x3FF8 && Addr <= 0x3FFF) {
    setDecode(true);
    return;
  }

  // DISABLE trap
  if(mspacman_is_disable_trap(Addr)) {
    setDecode(false);
    return;
  }

  pacman::ioWrite(Addr, Value);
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
