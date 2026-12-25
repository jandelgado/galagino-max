#include "../../catalog.h"
#if defined(GAME_FROGGER) || defined(GAME_ANTEATER) || defined(GAME_SCRAMBLE) || \
    defined(GAME_SUPERCOBRA) || defined(GAME_TURTLES) || defined(GAME_AMIDAR) || \
    defined(GAME_TIMEPLT) || defined(GAME_POOYAN) || defined(GAME_ROCNROPE) || \
    defined(GAME_TUTANKHM)

#include "konami_sound.h"
#include <string.h>

const KonamiSound::IdleLoops KonamiSound::NO_IDLE = {};

KonamiSound::KonamiSound(const Layout &l, const IdleLoops &loops)
  : layout(l),
    ay{Ay8910(l.ay_clock, l.ay_gain, l.ay_flags), Ay8910(l.ay_clock, l.ay_gain, l.ay_flags)} {
  memcpy(idle, loops, sizeof(idle));
}

void KonamiSound::attach(const uint8_t *r, uint16_t size, uint8_t *m) {
  rom = r;
  romSize = size;
  ram = m;
}

void KonamiSound::mapMemory(Z80Map &map) const {
  map.mapRead(0x0000, romSize - 1, rom);
  for (uint32_t a = layout.ram_base; a <= layout.ram_end; a += layout.ram_size) {
    map.mapRead(a, a + layout.ram_size - 1, ram);
    map.mapWrite(a, a + layout.ram_size - 1, ram);
  }
}

void KonamiSound::reset() {
  memset(regs, 0, sizeof(regs));
  memset(addr, 0, sizeof(addr));
  latchValue = 0;
  irqLast = 0;
  irqPending = 0;
  timerCycles = 0;
  debt = 0;
  pass = 0;
  parked = NOT_PARKED;
}

void KonamiSound::irq(uint8_t level) {
  const uint8_t high = level ? 1 : 0;
  switch (layout.irq) {
    case IRQ_RISING:
      if (high && !irqLast) {
        irqPending = 1;
      }
      break;
    case IRQ_FALLING:
      if (!high && irqLast) {
        irqPending = 1;
      }
      break;
  }
  irqLast = high;
}

void KonamiSound::beginFrame(uint32_t framePasses) {
  pass = 0;
  passes = framePasses;
  log.beginFrame(framePasses);
}

void KonamiSound::endFrame() {
  log.endFrame();
}

void KonamiSound::run(Z80 &z) {
  log.at(pass);
  const int32_t slice = (pass + 1) * FRAME_CYCLES / passes - pass * FRAME_CYCLES / passes;
  pass++;

  // parked: owe the slice while it stays in passes that loop again. An IRQ
  // comes where the owed cycles end, so they run first.
  if (parked != NOT_PARKED) {
    const bool irq = irqPending && z80IrqReady(z);
    if (!irq && pass < passes && debt + slice <= (int32_t)(idle[parked].pass * parkedPasses)) {
      debt += slice;
      return;
    }
    unpark(z);
  }

  debt += slice;
  while (debt > 0) {
    // the instruction after EI runs first: no IRQ, no park (MAME after_ei)
    if (!(z.IFF & IFF_SHADOW)) {
      takeIrq(z);
      const IdleLoop *l = idleAt(z.PC.W);
      if (l && park(*l)) {
        return;
      }
    }
    step(z);
  }
}

void KonamiSound::step(Z80 &z) {
  const int used = z80StepCycles(z);
  debt -= used;
  timerCycles += used;
  if (timerCycles >= TIMER_PERIOD) {
    timerCycles -= TIMER_PERIOD;
  }
}

// Charges the whole passes the debt covers, `stay` at most, but the last:
// that one runs, so registers and stack hold what a real pass left.
void KonamiSound::skipPasses(const IdleLoop &l, uint32_t stay) {
  const uint32_t whole = (uint32_t)(debt - 1) / l.pass;
  const uint32_t n = whole < stay ? whole : stay;
  if (n < 2) {
    return;
  }
  const int32_t cycles = (int32_t)(n - 1) * l.pass;
  debt -= cycles;
  timerCycles = (timerCycles + cycles) % TIMER_PERIOD;
}

const KonamiSound::IdleLoop *KonamiSound::idleAt(uint16_t pc) const {
  for (int i = 0; i < MAX_IDLE; i++) {
    if (idle[i].pc && idle[i].pc == pc) {
      return &idle[i];
    }
  }
  return nullptr;
}

// Passes from the loop head that loop again: port B at each pass's read
// keeps the branch. All of them: a timer that never ends the loop, or a
// flag only the IRQ handler sets.
uint32_t KonamiSound::stayingPasses(const IdleLoop &l) const {
  static const uint32_t ALL = 0x10000;  // > FRAME_CYCLES passes, no int32 overflow

  if (l.stay == STAY_ZERO) {
    const uint16_t at = (l.flag - layout.ram_base) % layout.ram_size;
    return ram[at] || ram[(at + 1) % layout.ram_size] ? 0 : ALL;
  }

  const bool set = l.stay == STAY_SET;
  uint16_t t = (timerCycles + l.read) % TIMER_PERIOD;
  const uint32_t period = TIMER_PERIOD / l.pass + 1;
  for (uint32_t n = 0; n < period; n++) {
    if (((timerValue(t) & l.mask) != 0) != set) {
      return n;
    }
    t = (t + l.pass) % TIMER_PERIOD;
  }
  return ALL;
}

// At a loop head with no IRQ to take: the CPU parks when the debt ends
// inside passes that loop again, else the passes it covers are charged.
// The frame's last run() does not park: the state at the frame end is
// that of plain stepping.
bool KonamiSound::park(const IdleLoop &l) {
  const uint32_t stay = stayingPasses(l);
  if (!stay) {
    return false;
  }
  if (pass < passes && debt <= (int32_t)(l.pass * stay)) {
    parked = (int8_t)(&l - idle);
    parkedPasses = stay;
    return true;
  }
  skipPasses(l, stay);
  return false;
}

// Runs the cycles owed in the loop, without IRQ checks: no IRQ was
// pending while they were owed.
void KonamiSound::unpark(Z80 &z) {
  const IdleLoop &l = idle[parked];
  parked = NOT_PARKED;

  skipPasses(l, parkedPasses);
  while (debt > 0) {
    step(z);
  }
}

// the IRQ waits for EI
void KonamiSound::takeIrq(Z80 &z) {
  if (!irqPending || !z80IrqReady(z)) {
    return;
  }
  irqPending = 0;
  IntZ80(&z, INT_RST38);
}

// Port B as MAME computes it from the sound CPU's cycles.
uint8_t KonamiSound::timerValue(uint16_t cycles) const {
  static const uint8_t TIMEPLT_TIMER[10] = {0x00, 0x10, 0x20, 0x30, 0x40, 0x90, 0xa0, 0xb0, 0xa0, 0xd0};
  static const uint16_t TIMEPLT_STEP = 512;
  // galaxian: the CPU clock is the counter clock / 8; LS393, LS93 and LS90
  // divide it by 16 * 16 * 2 * 8 * 5 * 2, the last divide-by-2 is B7
  static const uint8_t COUNTER_PER_CPU = 8;
  static const uint16_t HALF = TIMER_PERIOD * COUNTER_PER_CPU / 2;
  static const uint8_t HIGH_BITS = 0x0e;  // B1-B3 high, B0 grounded

  if (layout.timer == TIMER_TIMEPLT) {
    return TIMEPLT_TIMER[cycles / TIMEPLT_STEP];
  }

  uint16_t c = cycles * COUNTER_PER_CPU;
  const uint8_t b7 = c >= HALF;
  if (b7) {
    c -= HALF;
  }
  const uint8_t v = (b7 << 7) | (((c >> 14) & 1) << 6) | (((c >> 13) & 1) << 5) | (((c >> 11) & 1) << 4) | HIGH_BITS;
  if (layout.timer == TIMER_GALAXIAN) {
    return v;
  }

  // frogger: bits 3 and 5 swapped
  return (v & ~0x28) | ((v >> 2) & 0x08) | ((v << 2) & 0x20);
}

uint8_t KonamiSound::readReg(int chip) {
  const uint8_t r = addr[chip];
  if (chip == layout.io_ay && r == PORT_A) {
    return latchValue;
  }
  if (chip == layout.io_ay && r == PORT_B) {
    return timerValue(timerCycles);
  }
  return regs[chip * Ay8910::REG_COUNT + r];
}

void KonamiSound::writeReg(int chip, uint8_t v) {
  const uint8_t r = addr[chip];
  regs[chip * Ay8910::REG_COUNT + r] = v;
  if (r < PORT_A) {
    log.write(chip * Ay8910::REG_COUNT + r, v);
  }
}

// 0x4000 / 0x6000 data, 0x5000 / 0x7000 address of AY 0 / 1, mirrored
// within 4 KB
uint8_t KonamiSound::rd(uint16_t a) {
  if (layout.bus != BUS_MEMORY) {
    return 0xff;
  }
  switch (a & 0xf000) {
    case 0x4000:
      return readReg(0);
    case 0x6000:
      return readReg(1);
  }
  return 0xff;
}

void KonamiSound::wr(uint16_t a, uint8_t v) {
  if (layout.filter_base && a >= layout.filter_base && a <= layout.filter_end) {
    filterWrite((a - layout.filter_base) & SELECT_MASK);
    return;
  }
  if (layout.bus != BUS_MEMORY) {
    return;
  }
  switch (a & 0xf000) {
    case 0x4000:
      writeReg(0, v);
      return;
    case 0x5000:
      addr[0] = v & 0x0f;
      return;
    case 0x6000:
      writeReg(1, v);
      return;
    case 0x7000:
      addr[1] = v & 0x0f;
      return;
  }
}

uint8_t KonamiSound::in(uint8_t port) {
  for (int c = 0; c < layout.ays; c++) {
    if (port == layout.io[c].data) {
      return readReg(c);
    }
  }
  return 0x00;
}

void KonamiSound::out(uint8_t port, uint8_t v) {
  for (int c = 0; c < layout.ays; c++) {
    if (port == layout.io[c].addr) {
      addr[c] = v & 0x0f;
      return;
    }
    if (port == layout.io[c].data) {
      writeReg(c, v);
      return;
    }
  }
}

// Filter board: two bits per voice pick the capacitors of its RC low-pass.
// Goes through the log, so it changes in step with the AY writes.
void KonamiSound::filterWrite(uint16_t select) {
  log.write(FILTER_LO, select & 0xff);
  log.write(FILTER_HI, select >> 8);
}

// Cutoff of the RC filter per voice, from the capacitors switched in (a set
// select bit closes its CD4066 gate): 0.22 uF alone 720 Hz, 0.047 uF alone
// 3.4 kHz, both 600 Hz, none unfiltered. Two bits per voice; the latch chip
// on select bits 6-11, the other on 0-5 (MAME konami_sound_filter_w,
// timeplt_audio filter_w).
void KonamiSound::applyFilters(uint16_t select) {
  static const uint16_t CUTOFF_HZ[4] = {0, 720, 3400, 600};
  static const int VOICES_PER_CHIP = 3;
  static const int BITS_PER_VOICE = 2;
  static const int LATCH_CHIP_BIT = VOICES_PER_CHIP * BITS_PER_VOICE;

  if (select == filterSelect) {
    return;
  }
  filterSelect = select;

  for (int c = 0; c < layout.ays; c++) {
    const int first = c == layout.io_ay ? LATCH_CHIP_BIT : 0;
    for (int v = 0; v < VOICES_PER_CHIP; v++) {
      const int caps = (select >> (first + BITS_PER_VOICE * v)) & 3;
      ay[c].setLowpass(v, CUTOFF_HZ[caps]);
    }
  }
}

// Audio core: a logged write that is due
void KonamiSound::applyWrite(uint8_t reg, uint8_t v) {
  if (reg < AY_REGS) {
    ay[reg / Ay8910::REG_COUNT].write(reg % Ay8910::REG_COUNT, v);
  } else if (reg == FILTER_LO) {
    filterLo = v;
  } else {
    applyFilters(filterLo | (v << 8));
  }
}

// Two chips at full volume reach 2 * 3 * 15 * ay_gain (scramble: 630):
// clamped to the audio_mix.h contract instead of wrapping in Audio.
void KonamiSound::render(int16_t *out, int n) {
  log.play(
      out, n, [this](uint8_t reg, uint8_t v) { applyWrite(reg, v); },
      [this](int16_t *slice, int count) { Ay8910::renderBank(ay, layout.ays, slice, count); });
  audioClampAll(out, n, AUDIO_MAX);
}

#endif
