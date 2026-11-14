#ifndef MAPPED_Z80_H
#define MAPPED_Z80_H

#include "machineBase.h"
#include "../emulation/z80_map.h"

// Z80 machine whose plain RAM and ROM are served by a page table (Z80Map)
// instead of its own compare chain. Every Z80 machine derives from it; a
// machine supplies the table and handles only what the table leaves out.
//
//   StepZ80 -> RdZ80 (glue) --mapped page--> byte
//                          \--no page------> ioRead()   (I/O, registers)
//
// The glue in emulation.cpp calls read() / write() / fetch() directly: no
// virtual call for a mapped page. The active map and the running machine
// are static (one game runs at a time, its Z80s on one core).
class mappedZ80 : public machineBase {
public:
  mappedZ80() {
    running = this;
    z80Map = &Z80Map::none();
  }
  ~mappedZ80() override {
    if (running == this) {
      running = nullptr;
      z80Map = &Z80Map::none();
    }
  }

  // the same lookup for a machine's own accesses (idle skips, native
  // helpers, tests)
  unsigned char rdZ80(unsigned short addr) override;
  void wrZ80(unsigned short addr, unsigned char value) override;
  unsigned char opZ80(unsigned short addr) override;
  // opPrefixZ80 stays machineBase's (the virtual rdZ80): encrypted games
  // fetch prefixed opcodes through their opZ80 instead

  // The Z80 core's accesses (glue), once per opcode byte and operand
  static unsigned char read(unsigned short addr);
  static void write(unsigned short addr, unsigned char value);
  static unsigned char fetch(unsigned short addr);

protected:
  // accesses to pages the map does not hold
  virtual unsigned char ioRead(unsigned short addr) { return 0xff; }
  virtual void ioWrite(unsigned short addr, unsigned char value) { }
  virtual unsigned char ioFetch(unsigned short addr) { return ioRead(addr); }

  // True once after the map served a write. ioWrite never sees those: a
  // machine that skips idle loops asks here whether memory changed.
  bool takeMappedWrite() {
    const bool wrote = mappedWrite;
    mappedWrite = false;
    return wrote;
  }

  // Runs CPU n from now on, with its map (instead of assigning current_cpu).
  void selectCpu(uint8_t n, const Z80Map &map) {
    current_cpu = n;
    z80Map = &map;
  }

private:
  static mappedZ80 *running;     // the machine whose Z80 runs
  static const Z80Map *z80Map;   // of the running CPU
  static bool mappedWrite;
};

#endif // MAPPED_Z80_H
