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
  decode = false;
}

// pacman::start() caches pacman_rom, used in Pac-Man mode, and maps the RAM.
void mspacman::start(void) {
  pacman::start();
  pacrom_ptr = mspacman_pacrom.data();
  auxrom_ptr = mspacman_auxrom.data();
  mapRom();
}

void mspacman::setDecode(bool on) {
  if (on == decode) {
    return;
  }

  decode = on;
  mapRom();
}

// The ROM pages of the current mode. An access to a trap must reach
// ioRead / ioWrite, so a page with a trap that changes the mode stays
// unmapped; a trap into the mode that is already on does nothing.
//
//   page   0x0  0x1  0x2  0x3  0x8  0x9  0xa  0xb
//   Ms.     -    -    -    -    -    -   map  map   (disable traps)
//   Pac    map  map  map   -   map  map  map  map   (enable trap 0x3ff8)
void mspacman::mapRom() {
  if (decode) {
    map.unmap(0x0000, 0x3fff);
    map.unmap(0x8000, 0x9fff);
    map.mapRead(0xa000, 0xbfff, pacrom_ptr + 0x2000);
    return;
  }

  map.mapRead(0x0000, 0x2fff, rom_ptr);
  map.unmap(0x3000, 0x3fff);
  map.mapRead(0x8000, 0xbfff, rom_ptr);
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
