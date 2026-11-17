#ifndef KONAMI_SOUND_H
#define KONAMI_SOUND_H

#include <stdint.h>
#include "../../cpus/z80/Z80.h"
#include "../../emulation/ay8910.h"
#include "../../emulation/ay_log.h"
#include "../../emulation/z80_map.h"
#include "../../emulation/z80_step.h"

// Konami sound board of frogger, scramble, time pilot and their kin: a Z80,
// one or two AY-3-8910, the main CPU's command latch on AY port A, an LS90
// timer on port B, an IRQ line from the main CPU, optional RC filters.
// The machine owns the CPU interleave and calls run() once per loop pass;
// the board owns its chips. The sound Z80 runs FRAME_CYCLES per frame,
// spread over the passes; the timer counts those cycles.
//
//   main CPU --latch()--> port A --+
//            --irq()-----> RST 38  +--> sound Z80 --> AyLog --> render()
//   timer (Z80 cycles) -> port B --+
//
// AY writes go through an AyLog with their time in the frame, so the audio
// side plays fast volume and pitch steps in the slice they happened in.
// The Layout holds what differs per game.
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

  // edge on the line, held until the Z80 takes it (MAME HOLD_LINE)
  enum Irq : uint8_t {
    IRQ_RISING,   // time pilot (timeplt_audio sh_irqtrigger_w)
    IRQ_FALLING,  // galaxian boards (konami_sound_control_w)
  };

  // port B: counters clocked by the sound CPU clock (MAME)
  enum Timer : uint8_t {
    TIMER_GALAXIAN,  // konami_sound_timer_r: a value per 256 cycles (scramble)
    TIMER_FROGGER,   // the same with bits 3 and 5 swapped
    TIMER_TIMEPLT,   // timeplt_audio portB_r: a value per 512 cycles
  };

  struct IoPorts {
    uint8_t addr;
    uint8_t data;
  };

  struct Layout {
    Bus bus;
    uint8_t ays;            // 1 or 2
    uint8_t io_ay;          // chip whose port A = latch, port B = timer
    IoPorts io[MAX_AYS];    // BUS_IO: per chip
    uint16_t ram_base;      // sound RAM, mirrored up to ram_end
    uint16_t ram_size;
    uint16_t ram_end;
    uint16_t filter_base;   // RC filter select writes, select = (a - base) & 0xfff;
    uint16_t filter_end;    // 0 base: ignored
    Irq irq;
    Timer timer;
    uint8_t ay_inc;
    uint8_t ay_gain;
  };

  // sound Z80 cycles per 60 Hz frame: 14.318181 MHz / 8 / 60
  static const int32_t FRAME_CYCLES = 29830;

  explicit KonamiSound(const Layout &layout);

  // rom: romSize bytes at 0x0000, ram: layout.ram_size bytes
  void attach(const uint8_t *rom, uint16_t romSize, uint8_t *ram);
  void mapMemory(Z80Map &map) const;
  void reset();

  void latch(uint8_t v) { latchValue = v; }
  // IRQ line from the main CPU, level 0 = low
  void irq(uint8_t level);

  // frame of `passes` run() calls, each runs its share of FRAME_CYCLES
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
  static const uint16_t SELECT_MASK = 0x0fff;
  static const uint16_t TIMER_PERIOD = 5120;  // sound cycles until port B repeats

  uint8_t readReg(int chip);
  uint8_t timerValue() const;
  void takeIrq(Z80 &z);
  void writeReg(int chip, uint8_t v);
  void filterWrite(uint16_t select);
  void applyFilters(const uint8_t *r);

  const Layout layout;
  Log log;  // AY writes with their time in the frame, plus the filter select
  const uint8_t *rom = nullptr;
  uint16_t romSize = 0;
  uint8_t *ram = nullptr;
  Ay8910 ay[MAX_AYS];

  uint8_t regs[AY_REGS] = {};
  uint8_t addr[MAX_AYS] = {};
  uint8_t latchValue = 0;
  uint8_t irqLast = 0;
  uint8_t irqPending = 0;
  uint8_t eiShadow = 0;  // last instruction enabled IRQs (EI)
  uint16_t timerCycles = 0;  // sound cycles modulo TIMER_PERIOD
  int32_t debt = 0;          // cycles to run, below 0 when an instruction ran over
  uint32_t pass = 0;         // run() calls in the frame
  uint32_t passes = 1;
  uint16_t filterSelect = 0;  // audio core: filters as set
  uint8_t filterOn = 0;
};

#endif
