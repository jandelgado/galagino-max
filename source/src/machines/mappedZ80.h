#ifndef MAPPED_Z80_H
#define MAPPED_Z80_H

#include "machineBase.h"
#include "../emulation/z80_map.h"

// Z80 machine whose plain RAM and ROM are served by a page table (Z80Map)
// instead of its own compare chain. The four handlers below are the same
// code for every such machine and sit in IRAM once; a machine supplies the
// table and handles only what the table leaves out.
//
//   StepZ80 -> RdZ80 -> rdZ80() --mapped page--> byte
//                              \--no page------> ioRead()   (I/O, registers)
//
// A machine that does not derive from this class is not affected. A
// subclass that still overrides rdZ80 / wrZ80 / opZ80 itself keeps its own
// handlers and never reaches the table.
class mappedZ80 : public machineBase {
public:
  unsigned char rdZ80(unsigned short addr) override;
  void wrZ80(unsigned short addr, unsigned char value) override;
  unsigned char opZ80(unsigned short addr) override;
  // opPrefixZ80 stays machineBase's: the virtual rdZ80. A subclass with its
  // own handlers (Ms. Pac-Man) must get its own bytes after a prefix too.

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
  const Z80Map *z80Map = &Z80Map::none();  // of the running CPU
  bool mappedWrite = false;
};

#endif // MAPPED_Z80_H
