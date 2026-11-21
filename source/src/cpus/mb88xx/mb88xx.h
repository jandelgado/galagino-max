/*
 * Fujitsu MB88xx 4-bit MCU: MB8844 (1 KB ROM, 64 nibbles RAM) and MB8842
 * (2 KB ROM, 128 nibbles RAM). Port of MAME
 * src/devices/cpu/mb88xx/mb88xx.cpp (BSD-3-Clause, Ernesto Corvi). Used
 * by the Namco 54xx explosion generator and the 50xx score chip.
 *
 * Differences to MAME: no serial port (the 54xx never enables it), no
 * TC input, no 4-bit PLA. The board wiring comes from the virtual port
 * hooks of a subclass.
 */

#ifndef MB88XX_H
#define MB88XX_H

#include <stdint.h>

class Mb88 {
public:
  virtual ~Mb88() {}

  void reset();

  // rising edge requests the external interrupt, if enabled
  void set_irq(bool state);

  // runs whole instructions for `cycles` machine cycles (clock / 6);
  // the overshoot is taken from the next call
  void run(int cycles);

protected:
  // MB8844 sizes by default
  explicit Mb88(const uint8_t *rom, uint16_t romMask = MB8844_ROM_MASK, uint8_t ramMask = MB8844_RAM_MASK)
      : rom(rom), romMask(romMask), ramMask(ramMask) {}

  static const uint16_t MB8844_ROM_MASK = 0x3ff, MB8842_ROM_MASK = 0x7ff;
  static const uint8_t MB8844_RAM_MASK = 0x3f, MB8842_RAM_MASK = 0x7f;

  virtual uint8_t read_k() { return 0; }
  virtual void write_o(uint8_t value, uint8_t mask) {}
  virtual void write_p(uint8_t value) {}
  virtual uint8_t read_r(uint8_t port) { return 0; }
  virtual void write_r(uint8_t port, uint8_t value) {}

  // Wait loops: called after a taken backward jump with the new PA:PC.
  // Returns the machine cycles of one pass when the loop at pc only
  // repeats itself (no port access, RAM and registers unchanged), else 0.
  // run() skips the whole passes that end before the budget does.
  virtual uint8_t idlePass(uint16_t pc) const { return 0; }
  uint8_t ramAt(uint8_t a) const { return rdmem(a); }
  bool irqHigh() const { return irq_line; }

private:
  static const uint8_t RAM_SIZE = MB8842_RAM_MASK + 1;

  uint8_t fetch() const { return rom[((PA << 6) + PC) & romMask]; }
  void inc_pc();
  uint8_t rdmem(uint8_t a) const { return ram[a & ramMask] & 0x0f; }
  void wrmem(uint8_t a, uint8_t v) { ram[a & ramMask] = v & 0x0f; }
  uint8_t ea() const { return (X << 4) + Y; }
  void write_pla(uint8_t index);
  void increment_timer();
  void burn_cycles(int cycles);
  void step();
  void skipIdle();

  const uint8_t *rom;
  const uint16_t romMask;
  const uint8_t ramMask;
  uint8_t ram[RAM_SIZE] = {};

  uint8_t PC = 0, PA = 0;   // 6-bit offset, 5-bit page
  uint16_t SP[4] = {};      // return address + saved flags (bits 13-15)
  uint8_t SI = 0;
  uint8_t A = 0, X = 0, Y = 0;
  uint8_t st = 1, zf = 0, cf = 0, vf = 0, sf = 0, irq_line = 0;
  uint8_t pio = 0;
  uint8_t TH = 0, TL = 0, TP = 0, SB = 0;
  uint8_t pending_irq = 0;
  bool in_irq = false;
  bool jumpedBack = false;   // the last step was a taken backward jmp
  uint8_t o_output = 0;
  int icount = 0;
};

#endif
