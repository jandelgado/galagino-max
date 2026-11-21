#ifndef NAMCO06_H
#define NAMCO06_H

#include <stdint.h>

// Namco 06xx clock, MAME namco/namco06.cpp: a control write with clock
// bits 7-5 != 0 starts a clock of period tick << bits (tick: CPU cycles
// per 06xx input clock). The first falling edge comes at the next input
// clock (MAME) or half a period after the write (Pole Position's timing).
// Per period a falling edge raises the selected chips' chip select and the
// CPU NMI, the rising edge half a period later drops the chip select. In
// read mode (bit 4) the first NMI is left out: the chip needs a clock to
// put its first byte out.
//
//          ctrl write
//   CS         |   +---+   +---+
//              |___|   |___|   |___
//   NMI (write)    ^       ^
//   NMI (read)             ^       ^
class Namco06Timer {
public:
  static const uint8_t FALL = 1, RISE = 2, NMI = 4;   // advance() result bits

  explicit Namco06Timer(int32_t tick) : tick(tick) {}

  void stop() {
    next = -1;
    cs = false;
  }

  // first edge half a period (+ 1 cycle) after the write
  void ctrlWrite(uint8_t ctrl) { start(ctrl, (tick << (ctrl >> 5)) / 2); }

  // first edge after `firstEdge` cycles (MAME: toNextTick())
  void ctrlWrite(uint8_t ctrl, int32_t firstEdge) { start(ctrl, firstEdge - 1); }

  // cycles from `cycle` (CPU cycles since power on) to the next input clock
  int32_t toNextTick(uint32_t cycle) const { return tick - (int32_t)(cycle % (uint32_t)tick); }

  // edges passed in `cycles` CPU cycles
  uint8_t advance(int32_t cycles) {
    if (next < 0) {
      return 0;
    }
    uint8_t edges = 0;
    next -= cycles;
    while (next < 0) {
      cs = !cs;
      if (cs) {
        edges |= FALL | (stretch ? 0 : NMI);
        stretch = false;
      } else {
        edges |= RISE;
      }
      next += half;
    }
    return edges;
  }

  bool nmiDue(int32_t cycles) { return advance(cycles) & NMI; }

  // cycles until the next NMI, at most limit
  int32_t cyclesToNmi(int32_t limit) const {
    if (next < 0) {
      return limit;
    }
    int32_t n = (cs ? next + half : next) + 1;
    if (stretch) {
      n += 2 * half;
    }
    return n >= limit ? limit : n;
  }

  // cycles until the next edge, at most limit
  int32_t cyclesToEdge(int32_t limit) const {
    return next < 0 || next >= limit ? limit : next + 1;
  }

private:
  static const uint8_t READ = 0x10;

  void start(uint8_t ctrl, int32_t countdown) {
    const uint8_t shift = ctrl >> 5;
    if (!shift) {
      stop();
      return;
    }
    half = (tick << shift) / 2;
    next = countdown;
    cs = false;
    stretch = ctrl & READ;
  }

  const int32_t tick;
  int32_t half = 0;
  int32_t next = -1;   // cycles to the next edge, -1: stopped
  bool cs = false;     // chip select level
  bool stretch = false;
};

#endif
