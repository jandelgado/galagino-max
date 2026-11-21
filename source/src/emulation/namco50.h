#ifndef NAMCO50_H
#define NAMCO50_H

#include <stdint.h>

#include "../cpus/mb88xx/mb88xx.h"

// Namco 50xx score chip: MB8842 MCU running the 50xx ROM (namco50.zip),
// MAME namco/namco50.cpp. The CPU talks to it through a 06xx:
//
//   06xx data write --> cmd: K = cmd >> 4, R0 = cmd & 15
//   06xx ctrl bit 4 --> R2 (1 = read), taken at every 06xx falling edge,
//                       selected or not, kept while the 06xx stops
//   06xx chip select -> /IRQ: the MCU takes a command or puts the next
//                       answer byte on O
//   06xx data read  <-- O
//
// The MCU runs in the time of the CPU behind the 06xx: elapse() adds CPU
// cycles, every access first runs the MCU up to now, so the race between
// the CPU's NMI handler and the MCU's IRQ handler plays out as on the
// board. Emulation core only.
class Namco50 : public Mb88 {
public:
  enum Access : uint8_t { WRITE, READ };

  // 3.072 MHz Z80 per MCU cycle (1.536 MHz / 6)
  static const int32_t CPU_PER_MCU = 12;

  explicit Namco50(const uint8_t *rom) : Mb88(rom, MB8842_ROM_MASK, MB8842_RAM_MASK) {}

  void elapse(int32_t cpuCycles) { debt += cpuCycles; }

  // runs the MCU up to now; the owner calls it often (every few lines), so
  // a long quiet spell on the bus does not end in one long burst
  void sync() {
    const int32_t n = debt / CPU_PER_MCU;
    debt -= n * CPU_PER_MCU;
    if (n && !held) {
      run(n);
    }
  }

  void write(uint8_t data) {
    sync();
    cmd = data;
  }

  uint8_t read() {
    sync();
    return out;
  }

  // 06xx falling edge: the R/W line
  void setRw(Access access) {
    sync();
    rw = access;
  }

  // chip select from the 06xx clock
  void select(bool on) {
    sync();
    set_irq(on);
  }

  // reset line: a held chip does not run, release starts the program
  void hold(bool reset) {
    sync();
    if (reset && !held) {
      Mb88::reset();
    }
    held = reset;
  }

private:
  // Wait loops of the 50xx program (MAME dasm of 50xx.bin):
  //   01b: tsti / jmp $01e / jmp $01b      while the IRQ line is high
  //   01e: tsti / jmp $01e                 while the IRQ line is low
  //   04c: next command: read pointer M[7], queue M[10..1f], write pointer
  //        M[4]; empty slot -> jpa to 080: jpl $053 -> pointer back,
  //        c with M[4], jmp $04c while the queue is empty
  static const uint16_t WAIT_HIGH = 0x01b, WAIT_HIGH_PASS = 3;
  static const uint16_t WAIT_LOW = 0x01e, WAIT_LOW_PASS = 2;
  static const uint16_t WAIT_QUEUE = 0x04c, WAIT_QUEUE_PASS = 17;
  static const uint8_t QUEUE_READ = 0x07, QUEUE_WRITE = 0x04, QUEUE = 0x10;

  uint8_t idlePass(uint16_t pc) const override {
    switch (pc) {
      case WAIT_HIGH:
        return irqHigh() ? WAIT_HIGH_PASS : 0;
      case WAIT_LOW:
        return irqHigh() ? 0 : WAIT_LOW_PASS;
      case WAIT_QUEUE: {
        const uint8_t next = ramAt(QUEUE_READ);
        return (!ramAt(QUEUE + next) && ramAt(QUEUE_WRITE) == next) ? WAIT_QUEUE_PASS : 0;
      }
      default:
        return 0;
    }
  }

  uint8_t read_k() override { return cmd >> 4; }
  uint8_t read_r(uint8_t port) override {
    if (port == 0) {
      return cmd & 0x0f;
    }
    return port == 2 ? rw : 0;
  }
  void write_o(uint8_t value, uint8_t mask) override { out = (out & ~mask) | (value & mask); }

  int32_t debt = 0;
  uint8_t cmd = 0;
  uint8_t out = 0;
  uint8_t rw = WRITE;
  bool held = true;
};

#endif
