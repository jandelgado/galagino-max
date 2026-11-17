#ifndef KONAMI_SOUND_H
#define KONAMI_SOUND_H

#include <stdint.h>
#include "../../cpus/z80/Z80.h"
#include "../../emulation/ay8910.h"
#include "../../emulation/ay_log.h"
#include "../../emulation/z80_map.h"

// Konami sound board of frogger, scramble, time pilot and their kin: a Z80,
// one or two AY-3-8910, the main CPU's command latch on AY port A, an LS90
// timer on port B, an IRQ line from the main CPU, optional RC filters.
// The machine owns the CPU interleave and calls run() once per loop pass;
// the board owns its chips.
//
//   main CPU --latch()--> port A --+
//            --irq()-----> RST 38  +--> sound Z80 --> AY regs --> render()
//   timer (passes) -----> port B --+                   (or AyLog)
//
// Per game quirks of today's code live in the Layout, so every game sounds
// as before: instruction steps instead of cycles, the timer divisor, one
// shared AY address latch (scramble family), no frame markers (turtles).
class KonamiSound {
public:
  static const int MAX_AYS = 2;
  static const int AY_REGS = MAX_AYS * Ay8910::REG_COUNT;

  // filter select as three registers behind the chips' in the log
  static const int FILTER_LO = AY_REGS;
  static const int FILTER_HI = FILTER_LO + 1;
  static const int FILTER_ON = FILTER_LO + 2;
  static const int LOG_REGS = FILTER_ON + 1;
  typedef AyLog<LOG_REGS> Log;

  enum Bus : uint8_t {
    BUS_IO,      // AY chips on I/O ports (frogger, scramble)
    BUS_MEMORY,  // AY chips at 0x4000-0x7fff (time pilot)
  };

  enum Irq : uint8_t {
    IRQ_RISING,   // edge on the line, held until the Z80 enables interrupts
    IRQ_FALLING,  // as rising, on the falling edge (frogger)
    IRQ_PULSE,    // line level taken once per pass, even with interrupts off (anteater)
  };

  struct IoPorts {
    uint8_t addr;
    uint8_t data;
  };

  struct Layout {
    Bus bus;
    uint8_t ays;            // 1 or 2
    uint8_t io_ay;          // chip whose port A = latch, port B = timer
    bool shared_addr;       // one address latch for both chips
    IoPorts io[MAX_AYS];    // BUS_IO: per chip
    uint16_t ram_base;      // sound RAM, mirrored up to ram_end
    uint16_t ram_size;
    uint16_t ram_end;
    uint16_t filter_base;   // RC filter select writes, 0: ignored
    Irq irq;
    const uint8_t *timer;   // port B values, nullptr: reads 0
    uint8_t timer_len;
    uint8_t timer_div;      // timer ticks per value
    uint8_t steps;          // Z80 instructions per run()
    uint8_t step_ticks;     // timer ticks per instruction
    uint8_t pass_ticks;     // timer ticks per run()
    bool frame_markers;     // log frames: beginFrame() / endFrame() reach the log
    uint8_t ay_inc;
    uint8_t ay_gain;
  };

  // LS90 bi-quinary counter values of the scramble / time pilot boards
  static const uint8_t TIMER[10];

  // log: AY writes with their time in the frame, played by render(); nullptr
  // renders the registers as they are
  explicit KonamiSound(const Layout &layout, Log *log = nullptr);

  // rom: romSize bytes at 0x0000, ram: layout.ram_size bytes
  void attach(const uint8_t *rom, uint16_t romSize, uint8_t *ram);
  void mapMemory(Z80Map &map) const;
  void reset();

  void latch(uint8_t v) { latchValue = v; }
  // IRQ line from the main CPU, level 0 = low
  void irq(uint8_t level);

  // frame of `passes` run() calls, for the log
  void beginFrame(uint32_t passes);
  void endFrame();
  void run(Z80 &z);

  // BUS_MEMORY decode of the sound Z80's unmapped accesses; wr() also takes
  // the filter select on BUS_IO boards
  uint8_t rd(uint16_t a);
  void wr(uint16_t a, uint8_t v);
  // BUS_IO decode
  uint8_t in(uint8_t port);
  void out(uint8_t port, uint8_t v);

  void render(int16_t *out, int n);

private:
  static const uint8_t PORT_A = 14;
  static const uint8_t PORT_B = 15;
  static const uint16_t FILTER_SIZE = 0x1000;

  uint8_t &addrOf(int chip) { return addr[layout.shared_addr ? 0 : chip]; }
  uint8_t readReg(int chip);
  void writeReg(int chip, uint8_t v);
  void filterWrite(uint16_t select);
  void applyFilters(const uint8_t *r);

  const Layout layout;
  Log *const log;
  const uint8_t *rom = nullptr;
  uint16_t romSize = 0;
  uint8_t *ram = nullptr;
  Ay8910 ay[MAX_AYS];

  uint8_t regs[AY_REGS] = {};
  uint8_t addr[MAX_AYS] = {};
  uint8_t latchValue = 0;
  uint8_t irqLast = 0;
  uint8_t irqPending = 0;
  uint32_t ticks = 0;   // timer clock
  uint32_t pass = 0;    // run() calls in the frame
  uint16_t filterSelect = 0;  // audio core: filters as set
  uint8_t filterOn = 0;
};

#endif
