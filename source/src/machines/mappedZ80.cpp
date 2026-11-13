#include "mappedZ80.h"

// Once per opcode byte and operand of every mapped Z80 game: in IRAM on
// all builds (no GAME_NO_IRAM switch: this is the code the map exists to
// keep out of the flash cache).
HAL_FAST_CODE unsigned char mappedZ80::rdZ80(unsigned short addr) {
  const uint8_t *page = z80Map->readPage(addr);
  if (page) {
    return page[Z80Map::offset(addr)];
  }
  return ioRead(addr);
}

HAL_FAST_CODE void mappedZ80::wrZ80(unsigned short addr, unsigned char value) {
  uint8_t *page = z80Map->writePage(addr);
  if (page) {
    page[Z80Map::offset(addr)] = value;
    mappedWrite = true;
    return;
  }
  ioWrite(addr, value);
}

HAL_FAST_CODE unsigned char mappedZ80::opZ80(unsigned short addr) {
  const uint8_t *page = z80Map->fetchPage(addr);
  if (page) {
    return page[Z80Map::offset(addr)];
  }
  return ioFetch(addr);
}
