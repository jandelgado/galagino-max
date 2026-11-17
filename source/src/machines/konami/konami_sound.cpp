#include "../../catalog.h"
#if defined(GAME_FROGGER) || defined(GAME_ANTEATER) || defined(GAME_SCRAMBLE) || \
    defined(GAME_SUPERCOBRA) || defined(GAME_TURTLES) || defined(GAME_AMIDAR) || \
    defined(GAME_TIMEPLT) || defined(GAME_POOYAN) || defined(GAME_ROCNROPE) || \
    defined(GAME_TUTANKHM)

#include "konami_sound.h"
#include <string.h>

KonamiSound::KonamiSound(const Layout &l)
  : layout(l),
    ay{Ay8910(l.ay_inc, l.ay_gain), Ay8910(l.ay_inc, l.ay_gain)} {}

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
  eiShadow = 0;
  timerCycles = 0;
  debt = 0;
  pass = 0;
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
  debt += (pass + 1) * FRAME_CYCLES / passes - pass * FRAME_CYCLES / passes;
  pass++;

  while (debt > 0) {
    if (!eiShadow) {
      takeIrq(z);
    }

    // EI enables IRQs only after the instruction that follows it
    const uint8_t wasOn = z.IFF & IFF_1;
    const int used = z80StepCycles(z);
    eiShadow = !wasOn && (z.IFF & IFF_1);
    debt -= used;
    timerCycles += used;
    if (timerCycles >= TIMER_PERIOD) {
      timerCycles -= TIMER_PERIOD;
    }
  }
}

// the IRQ waits for EI
void KonamiSound::takeIrq(Z80 &z) {
  if (!irqPending || !(z.IFF & IFF_1)) {
    return;
  }
  irqPending = 0;
  IntZ80(&z, INT_RST38);
}

// Port B as MAME computes it from the sound CPU's cycles.
uint8_t KonamiSound::timerValue() const {
  static const uint8_t TIMEPLT_TIMER[10] = {0x00, 0x10, 0x20, 0x30, 0x40, 0x90, 0xa0, 0xb0, 0xa0, 0xd0};
  static const uint16_t TIMEPLT_STEP = 512;
  // galaxian: the CPU clock is the counter clock / 8; LS393, LS93 and LS90
  // divide it by 16 * 16 * 2 * 8 * 5 * 2, the last divide-by-2 is B7
  static const uint8_t COUNTER_PER_CPU = 8;
  static const uint16_t HALF = TIMER_PERIOD * COUNTER_PER_CPU / 2;
  static const uint8_t HIGH_BITS = 0x0e;  // B1-B3 high, B0 grounded

  if (layout.timer == TIMER_TIMEPLT) {
    return TIMEPLT_TIMER[timerCycles / TIMEPLT_STEP];
  }

  uint16_t c = timerCycles * COUNTER_PER_CPU;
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
    return timerValue();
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
  log.write(FILTER_ON, 1);
}

// Cutoff of the RC filter per voice, from the capacitors switched in (a set
// select bit closes its CD4066 gate): 0.22 uF alone 720 Hz, 0.047 uF alone
// 3.4 kHz, both 600 Hz, none unfiltered. Two bits per voice; the latch chip
// on select bits 6-11, the other on 0-5 (MAME konami_sound_filter_w,
// timeplt_audio filter_w).
void KonamiSound::applyFilters(const uint8_t *r) {
  static const uint16_t CUTOFF_HZ[4] = {0, 720, 3400, 600};
  static const int VOICES_PER_CHIP = 3;
  static const int BITS_PER_VOICE = 2;
  static const int LATCH_CHIP_BIT = VOICES_PER_CHIP * BITS_PER_VOICE;

  if (!r[FILTER_ON]) {
    return;
  }
  const uint16_t select = r[FILTER_LO] | (r[FILTER_HI] << 8);
  if (select == filterSelect && filterOn) {
    return;
  }
  filterSelect = select;
  filterOn = 1;

  for (int c = 0; c < layout.ays; c++) {
    const int first = c == layout.io_ay ? LATCH_CHIP_BIT : 0;
    for (int v = 0; v < VOICES_PER_CHIP; v++) {
      const int caps = (select >> (first + BITS_PER_VOICE * v)) & 3;
      ay[c].setLowpass(v, CUTOFF_HZ[caps]);
    }
  }
}

// Two chips at full volume reach 2 * 3 * 15 * ay_gain (scramble: 630):
// clamped to the audio_mix.h contract instead of wrapping in Audio.
void KonamiSound::render(int16_t *out, int n) {
  log.play(out, n, [this](const uint8_t *r, int16_t *slice, int count) {
    applyFilters(r);
    Ay8910::renderBank(ay, layout.ays, r, slice, count);
  });
  audioClampAll(out, n, AUDIO_MAX);
}

#endif
