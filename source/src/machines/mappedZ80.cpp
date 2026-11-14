#include "mappedZ80.h"

mappedZ80 *mappedZ80::running = nullptr;
const Z80Map *mappedZ80::z80Map = &Z80Map::none();
bool mappedZ80::mappedWrite = false;

// The glue's lookup, once per opcode byte and operand of every Z80 game: in
// IRAM on all builds (an inline header version was emitted out of line in
// flash)
HAL_FAST_CODE unsigned char mappedZ80::read(unsigned short addr) {
  const uint8_t *page = z80Map->readPage(addr);
  if (page) {
    return page[Z80Map::offset(addr)];
  }
  return running->ioRead(addr);
}

HAL_FAST_CODE void mappedZ80::write(unsigned short addr, unsigned char value) {
  uint8_t *page = z80Map->writePage(addr);
  if (page) {
    page[Z80Map::offset(addr)] = value;
    mappedWrite = true;
    return;
  }
  running->ioWrite(addr, value);
}

HAL_FAST_CODE unsigned char mappedZ80::fetch(unsigned short addr) {
  const uint8_t *page = z80Map->fetchPage(addr);
  if (page) {
    return page[Z80Map::offset(addr)];
  }
  return running->ioFetch(addr);
}

// A machine's own accesses: in IRAM on all builds (no GAME_NO_IRAM switch),
// idle skips call them per pass
HAL_FAST_CODE unsigned char mappedZ80::rdZ80(unsigned short addr) {
  return read(addr);
}

HAL_FAST_CODE void mappedZ80::wrZ80(unsigned short addr, unsigned char value) {
  write(addr, value);
}

HAL_FAST_CODE unsigned char mappedZ80::opZ80(unsigned short addr) {
  return fetch(addr);
}
