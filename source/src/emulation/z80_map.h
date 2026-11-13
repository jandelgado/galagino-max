#ifndef Z80_MAP_H
#define Z80_MAP_H

#include <assert.h>
#include <stdint.h>

// Address space of one Z80 as a page table, so that plain RAM and ROM are
// served by one shared lookup (emulation.cpp RdZ80 / WrZ80 / OpZ80_INL)
// instead of a compare chain per machine.
//
//   address 0x4abc -> page 0x12 -> read[0x12] = memory + 0x800 -> byte 0x2bc of it
//   address 0x5000 -> page 0x14 -> read[0x14] = nullptr        -> machine->rdZ80(0x5000)
//
// A page is mapped only if every byte of it is plain memory: a null entry
// (I/O, registers, a write with a side effect, ROM for writes) sends the
// access to the machine's rdZ80 / wrZ80 / opZ80, as without a map. 1 KB
// pages: the smallest RAM block of the boards (video RAM, sound RAM) fills
// one, for 768 bytes of RAM per map. A page that mixes RAM and I/O stays
// unmapped as a whole.
class Z80Map {
public:
  static const uint8_t PAGE_SHIFT = 10;
  static const uint32_t PAGE_BYTES = 1u << PAGE_SHIFT;
  static const uint8_t PAGES = 0x10000 >> PAGE_SHIFT;

  // first..last: whole pages, e.g. 0x4000, 0x47ff; memory: the byte of `first`
  void mapRead(uint16_t first, uint16_t last, const uint8_t *memory) {
    for (uint8_t p = firstPage(first, last); p <= (last >> PAGE_SHIFT); p++, memory += PAGE_BYTES) {
      // opcodes follow the data until mapFetch() sets them apart
      if (fetch[p] == read[p]) {
        fetch[p] = memory;
      }
      read[p] = memory;
    }
  }

  void mapWrite(uint16_t first, uint16_t last, uint8_t *memory) {
    for (uint8_t p = firstPage(first, last); p <= (last >> PAGE_SHIFT); p++, memory += PAGE_BYTES) {
      write[p] = memory;
    }
  }

  // opcode bytes that differ from the data at the same address (encrypted ROM)
  void mapFetch(uint16_t first, uint16_t last, const uint8_t *opcodes) {
    for (uint8_t p = firstPage(first, last); p <= (last >> PAGE_SHIFT); p++, opcodes += PAGE_BYTES) {
      fetch[p] = opcodes;
    }
  }

  // opcodes the machine decodes itself (ioFetch) while data reads stay
  // mapped, e.g. commando's decrypted ROM. Call after mapRead: a later
  // mapRead of these pages leaves the fetch unmapped.
  void unmapFetch(uint16_t first, uint16_t last) {
    for (uint8_t p = firstPage(first, last); p <= (last >> PAGE_SHIFT); p++) {
      fetch[p] = nullptr;
    }
  }

  void unmap(uint16_t first, uint16_t last) {
    for (uint8_t p = firstPage(first, last); p <= (last >> PAGE_SHIFT); p++) {
      read[p] = fetch[p] = nullptr;
      write[p] = nullptr;
    }
  }

  // page of an address, null: ask the machine
  const uint8_t *readPage(uint16_t addr) const { return read[addr >> PAGE_SHIFT]; }
  const uint8_t *fetchPage(uint16_t addr) const { return fetch[addr >> PAGE_SHIFT]; }
  uint8_t *writePage(uint16_t addr) const { return write[addr >> PAGE_SHIFT]; }
  static uint16_t offset(uint16_t addr) { return addr & (PAGE_BYTES - 1); }

  // the map of a machine that has none: nothing mapped (in flash)
  static const Z80Map &none() {
    static const Z80Map empty = Z80Map();
    return empty;
  }

private:
  static uint8_t firstPage(uint16_t first, uint16_t last) {
    assert(offset(first) == 0 && offset(last) == PAGE_BYTES - 1 && first < last);
    return first >> PAGE_SHIFT;
  }

  const uint8_t *read[PAGES] = {};
  const uint8_t *fetch[PAGES] = {};
  uint8_t *write[PAGES] = {};
};

#endif // Z80_MAP_H
