#ifndef MEM_MAP_H
#define MEM_MAP_H

#include <assert.h>
#include <stdint.h>
#include "mem_pages.h"

// Address space of one CPU as a page table, so that plain RAM and ROM are
// served by one shared lookup instead of a compare chain per machine: Z80
// in mappedZ80, 6502 in the core (m6502_t::map).
//
//   address 0x4abc -> page 0x12 -> read[0x12] = memory + 0x800 -> byte 0x2bc of it
//   address 0x5000 -> page 0x14 -> read[0x14] = nullptr        -> machine's handler
//
// A page is mapped only if every byte of it is plain memory: a null entry
// (I/O, registers, a write with a side effect, ROM for writes) sends the
// access to the machine's handler, as without a map. 1 KB pages: the
// smallest RAM block of the boards (video RAM, sound RAM) fills one, for
// 768 bytes of RAM per map. A page that mixes RAM and I/O stays unmapped as
// a whole.
class MemMap {
public:
  static const uint8_t PAGE_SHIFT = MEM_PAGE_SHIFT;
  static const uint32_t PAGE_BYTES = 1u << PAGE_SHIFT;
  static const uint8_t PAGES = MEM_PAGES;

  // first..last: whole pages, e.g. 0x4000, 0x47ff; memory: the byte of `first`
  void mapRead(uint16_t first, uint16_t last, const uint8_t *memory) {
    for (uint8_t p = firstPage(first, last); p <= (last >> PAGE_SHIFT); p++, memory += PAGE_BYTES) {
      // opcodes follow the data until mapFetch() sets them apart
      if (tables.fetch[p] == tables.read[p]) {
        tables.fetch[p] = memory;
      }
      tables.read[p] = memory;
    }
  }

  void mapWrite(uint16_t first, uint16_t last, uint8_t *memory) {
    for (uint8_t p = firstPage(first, last); p <= (last >> PAGE_SHIFT); p++, memory += PAGE_BYTES) {
      tables.write[p] = memory;
    }
  }

  // opcode bytes that differ from the data at the same address (encrypted ROM)
  void mapFetch(uint16_t first, uint16_t last, const uint8_t *opcodes) {
    for (uint8_t p = firstPage(first, last); p <= (last >> PAGE_SHIFT); p++, opcodes += PAGE_BYTES) {
      tables.fetch[p] = opcodes;
    }
  }

  // opcodes the machine decodes itself (ioFetch) while data reads stay
  // mapped, e.g. commando's decrypted ROM. Call after mapRead: a later
  // mapRead of these pages leaves the fetch unmapped.
  void unmapFetch(uint16_t first, uint16_t last) {
    for (uint8_t p = firstPage(first, last); p <= (last >> PAGE_SHIFT); p++) {
      tables.fetch[p] = nullptr;
    }
  }

  void unmap(uint16_t first, uint16_t last) {
    for (uint8_t p = firstPage(first, last); p <= (last >> PAGE_SHIFT); p++) {
      tables.read[p] = tables.fetch[p] = nullptr;
      tables.write[p] = nullptr;
    }
  }

  // page of an address, null: ask the machine
  const uint8_t *readPage(uint16_t addr) const { return tables.read[addr >> PAGE_SHIFT]; }
  const uint8_t *fetchPage(uint16_t addr) const { return tables.fetch[addr >> PAGE_SHIFT]; }
  uint8_t *writePage(uint16_t addr) const { return tables.write[addr >> PAGE_SHIFT]; }
  static uint16_t offset(uint16_t addr) { return addr & (PAGE_BYTES - 1); }

  // the tables for a CPU core
  const MemPages *pages() const { return &tables; }

  // the map of a machine that has none: nothing mapped (in flash)
  static const MemMap &none() {
    static const MemMap empty = MemMap();
    return empty;
  }

private:
  static uint8_t firstPage(uint16_t first, uint16_t last) {
    assert(offset(first) == 0 && offset(last) == PAGE_BYTES - 1 && first < last);
    return first >> PAGE_SHIFT;
  }

  MemPages tables = {};
};

#endif // MEM_MAP_H
