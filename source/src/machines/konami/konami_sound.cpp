#include "../../catalog.h"
#if defined(GAME_FROGGER) || defined(GAME_ANTEATER) || defined(GAME_SCRAMBLE) || \
    defined(GAME_SUPERCOBRA) || defined(GAME_TURTLES) || defined(GAME_AMIDAR) || \
    defined(GAME_TIMEPLT) || defined(GAME_POOYAN) || defined(GAME_ROCNROPE) || \
    defined(GAME_TUTANKHM)

#include "konami_sound.h"
#include <string.h>

const uint8_t KonamiSound::TIMER[10] = {0x00, 0x10, 0x20, 0x30, 0x40, 0x90, 0xa0, 0xb0, 0xa0, 0xd0};

KonamiSound::KonamiSound(const Layout &l, Log *aylog)
  : layout(l),
    log(aylog),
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
  ticks = 0;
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
    case IRQ_PULSE:
      irqPending = high;
      break;
  }
  irqLast = high;
}

void KonamiSound::beginFrame(uint32_t passes) {
  pass = 0;
  if (log && layout.frame_markers) {
    log->beginFrame(passes);
  }
}

void KonamiSound::endFrame() {
  if (log && layout.frame_markers) {
    log->endFrame();
  }
}

void KonamiSound::run(Z80 &z) {
  if (log && layout.frame_markers) {
    log->at(pass);
  }
  pass++;

  for (int s = 0; s < layout.steps; s++) {
    StepZ80(&z);
    ticks += layout.step_ticks;
  }
  ticks += layout.pass_ticks;

  // the IRQ waits for EI (pulse: taken or lost now)
  if (!irqPending) {
    return;
  }
  if (layout.irq != IRQ_PULSE && !(z.IFF & IFF_1)) {
    return;
  }
  irqPending = 0;
  IntZ80(&z, INT_RST38);
}

uint8_t KonamiSound::readReg(int chip) {
  const uint8_t r = addrOf(chip);
  if (chip == layout.io_ay && r == PORT_A) {
    return latchValue;
  }
  if (chip == layout.io_ay && r == PORT_B) {
    return layout.timer ? layout.timer[(ticks / layout.timer_div) % layout.timer_len] : 0;
  }
  return regs[chip * Ay8910::REG_COUNT + r];
}

void KonamiSound::writeReg(int chip, uint8_t v) {
  const uint8_t r = addrOf(chip);
  regs[chip * Ay8910::REG_COUNT + r] = v;
  if (log && r < PORT_A) {
    log->write(chip * Ay8910::REG_COUNT + r, v);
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
  if (layout.filter_base && a >= layout.filter_base && a < layout.filter_base + FILTER_SIZE) {
    filterWrite(a - layout.filter_base);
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
      addrOf(0) = v & 0x0f;
      return;
    case 0x6000:
      writeReg(1, v);
      return;
    case 0x7000:
      addrOf(1) = v & 0x0f;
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
      addrOf(c) = v & 0x0f;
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
  if (!log) {
    return;
  }
  log->write(FILTER_LO, select & 0xff);
  log->write(FILTER_HI, select >> 8);
  log->write(FILTER_ON, 1);
}

// Cutoff of the RC filter per voice, from the capacitors switched in:
// 0.22 uF alone 720 Hz, 0.047 uF alone 3.4 kHz, both 600 Hz, none unfiltered.
void KonamiSound::applyFilters(const uint8_t *r) {
  static const uint16_t CUTOFF_HZ[4] = {0, 720, 3400, 600};
  static const int VOICES_PER_CHIP = 3;

  if (!r[FILTER_ON]) {
    return;
  }
  const uint16_t select = r[FILTER_LO] | (r[FILTER_HI] << 8);
  if (select == filterSelect && filterOn) {
    return;
  }
  filterSelect = select;
  filterOn = 1;

  for (int v = 0; v < layout.ays * VOICES_PER_CHIP; v++) {
    const int caps = ~(select >> (2 * v)) & 3;
    ay[v / VOICES_PER_CHIP].setLowpass(v % VOICES_PER_CHIP, CUTOFF_HZ[caps]);
  }
}

void KonamiSound::render(int16_t *out, int n) {
  if (!log) {
    Ay8910::renderBank(ay, layout.ays, regs, out, n);
    return;
  }
  log->play(out, n, [this](const uint8_t *r, int16_t *slice, int count) {
    applyFilters(r);
    Ay8910::renderBank(ay, layout.ays, r, slice, count);
  });
}

#endif
