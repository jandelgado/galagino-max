#ifndef YM3526_H
#define YM3526_H

#include <stdint.h>

class Ym3526Fm;

// Yamaha YM3526 (OPL) port on the emulation core: address latch, timers,
// status and IRQ (ymfm fm_engine_base / ym3526). Synth registers ($08,
// $20-$F5) go to the Ym3526Fm ring, rendered by the owning machine on the
// audio core. CSM ($08 b7) is not emulated: no traced game sets it.
//
// Status: b7 IRQ, b6 timer 1, b5 timer 2, b1-b2 always set. A masked
// timer ($04 b6/b5) neither shows its flag nor raises the IRQ.
class Ym3526 {
public:
  explicit Ym3526(Ym3526Fm *fm) : fm(fm) {}

  // chip reset: address latch, timers and status cleared
  void reset();

  // emulation core: the CPU's port writes
  void writeAddress(uint8_t a) { addr = a; }
  void writeData(uint8_t value);

  uint8_t readStatus() const { return (status & ~statusMask()) | STATUS_FIXED; }
  bool irq() const { return status & STATUS_IRQ; } // IRQ line, active high

  // advance the timers by chip clock cycles
  void tick(uint32_t chip_cycles);
  // chip cycles to the next unmasked timer overflow, UINT32_MAX if none
  uint32_t cyclesToIrq() const;

private:
  static const uint32_t CYCLES_PER_TICK = 72; // prescale 4 x 18 operators
  static const uint32_t T2_DIVIDER = 16;      // timer 2 counts every 16 ticks
  static const uint8_t STATUS_IRQ = 0x80;
  static const uint8_t STATUS_T1 = 0x40;
  static const uint8_t STATUS_T2 = 0x20;
  static const uint8_t STATUS_FLAGS = 0x78;
  static const uint8_t STATUS_FIXED = 0x06;

  Ym3526Fm *fm;
  uint8_t addr = 0;
  uint8_t t1_val = 0; // reg $02
  uint8_t t2_val = 0; // reg $03
  uint8_t mode = 0;   // reg $04
  uint8_t status = 0;
  bool t1_run = false;
  bool t2_run = false;
  uint32_t t1_left = 0;
  uint32_t t2_left = 0;
  uint32_t clocks = 0; // chip cycles, phase of the free-running x16 divider

  uint8_t statusMask() const { return mode & STATUS_FLAGS; }
  uint32_t period1() const { return (1024u - 4u * t1_val) * CYCLES_PER_TICK; }
  uint32_t period2() const { return T2_DIVIDER * (256u - t2_val) * CYCLES_PER_TICK; }
  void writeMode(uint8_t value);
  void updateIrq();
  uint32_t run(uint32_t cycles, uint32_t left, uint8_t flag);
};

#endif
