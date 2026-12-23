#include "williams_board.h"
#include <string.h>

// IN2 bits (same on all three games)
static const uint8_t IN2_AUTO_UP = 0x01, IN2_ADVANCE = 0x02, IN2_COIN1 = 0x10;
static const int VA11_PERIOD = 32, VA11_LAST = 224, COUNT240_LINE = 240;
static const uint8_t PIA_INPUTS = 0, PIA_SYSTEM = 1;
static const uint8_t CMOS_HIGH_BITS = 0xf0;  // 4 bit CMOS reads 1 in b4-7
static const uint32_t IRQ_ENTRY_CYCLES = 19;  // push entire state + vector

WilliamsBoard::WilliamsBoard(const BoardConfig &c, Ram *r, uint8_t *scanA, uint8_t *scanB,
                             const uint8_t *soundRom)
  : ram(r->bytes), mem(r->map), cfg(c), soundRomPtr(soundRom) {
  scan.attach(scanA, scanB);
}

void WilliamsBoard::bindMemory(uint8_t *cmosRam, uint8_t *soundRam) {
  cmos = cmosRam;
  snd.attach(soundRomPtr, cfg.soundRomBase, soundRam, cfg.speech);
}

void WilliamsBoard::reset() {
  memset(ram, 0, RAM_SIZE);
  memset(cmos, 0, cfg.cmosMask + 1);  // cold boot: the Advance pulse restores factory settings
  memset(palette, 0, sizeof(palette));
  scan.clear();
  pia[PIA_INPUTS].reset();
  pia[PIA_SYSTEM].reset();
  snd.reset();
  cycles = soundCycles = stall = frame = idleStart = 0;
  touched = true;  // no pass recorded yet
  keyState = 0;
  memset(&cpu6809, 0, sizeof(cpu6809));
  mem.mapRead(0x0000, RAM_SIZE - 1, ram);
  mapRom();
  m6809_reset_map(&cpu6809, mem.pages());
}

bool WilliamsBoard::booted() const { return frame >= cfg.advanceFrame + ADVANCE_FRAMES; }
void WilliamsBoard::setKeys(unsigned int k) { keyState = k; }
unsigned int WilliamsBoard::keys() const { return booted() ? keyState : 0; }
m6809_state *WilliamsBoard::cpu() { return &cpu6809; }
const Scanout &WilliamsBoard::scanout() const { return scan; }
WilliamsSound &WilliamsBoard::sound() { return snd; }
uint8_t WilliamsBoard::ramByte(uint16_t addr) const { return ram[addr]; }
void HAL_HOT_CODE WilliamsBoard::addStall(uint32_t c) { stall += c; }

// One frame in 4-line slices: beam inputs, 6809, 6808, scanout copy
void HAL_HOT_CODE WilliamsBoard::runFrame() {
  frameInputs();
  for (int line = 0; line < LINES; line += SLICE_LINES) {
    beam(line);
    runMain((line + SLICE_LINES) * CYCLES_PER_LINE);
    syncSound();
    scan.capture(ram, cfg.firstByteCol, line, SLICE_LINES, palette);
  }
  scan.flip();
  cycles -= FRAME_CYCLES;  // keep the overshoot of the last instruction
  idleStart -= FRAME_CYCLES;
  soundCycles -= FRAME_CYCLES;
  frame++;
}

// VA11 into PIA1 CB1 every 32 lines (not at 256), COUNT240 into CA1
void WilliamsBoard::beam(int line) {
  if (line % VA11_PERIOD == 0 && line <= VA11_LAST) {
    pia[PIA_SYSTEM].cb1(line & VA11_PERIOD);
  }
  if (line == 0) {
    pia[PIA_SYSTEM].ca1(false);
  } else if (line == COUNT240_LINE) {
    pia[PIA_SYSTEM].ca1(true);
  }
}

// The PIA IRQ is a level: m6809_irq() per instruction while it is high
// (the core only takes an IRQ inside m6809_irq(), masked ones stay pending)
void HAL_HOT_CODE WilliamsBoard::runMain(uint32_t until) {
  while (cycles < until) {
    if (pia[PIA_SYSTEM].irq()) {
      const uint16_t pc = cpu6809.PC;
      m6809_irq(&cpu6809);
      if (cpu6809.PC != pc) {
        cycles += IRQ_ENTRY_CYCLES;  // m6809_step() resets the core's count
      }
    } else {
      cpu6809.irq_pending = 0;
    }
    const uint16_t pc = cpu6809.PC;
    cycles += m6809_step(&cpu6809, 1);
    cycles += stall;
    stall = 0;
    if (cpu6809.PC <= pc) {  // backward jump: a loop pass ended
      skipIdle(until);
    }
  }
}

// A pass that came back to the same PC with the same registers, without
// writes or I/O reads, repeats unchanged until the IRQ (Joust's TST ,X /
// BNE, Robotron's and Defender's flag polls). The IRQ line only moves at
// slice boundaries or on PIA accesses, so the whole passes that fit the
// slice run at once; the cut pass is stepped.
void HAL_HOT_CODE WilliamsBoard::skipIdle(uint32_t until) {
  const m6809_state &c = cpu6809;
  const bool same = !touched && !c.halted && c.PC == idle.PC && c.A == idle.A &&
                    c.B == idle.B && c.X == idle.X && c.Y == idle.Y && c.U == idle.U &&
                    c.S == idle.S && c.DP == idle.DP && c.CC == idle.CC;
  const uint32_t pass = cycles - idleStart;
  idle = c;
  idleStart = cycles;
  touched = false;
  // an unmasked IRQ line is taken before the next instruction
  if (!same || cycles >= until || (pia[PIA_SYSTEM].irq() && !(c.CC & M6809_CC_I))) {
    return;
  }

  cycles += (until - cycles) / pass * pass;
  idleStart = cycles;
}

uint8_t HAL_HOT_CODE WilliamsBoard::videoCounter() const {
  const uint32_t line = cycles / CYCLES_PER_LINE;
  return line < 0x100 ? (line & 0xfc) : 0xfc;
}

uint8_t WilliamsBoard::in2() {
  uint8_t v = cfg.autoUp ? IN2_AUTO_UP : 0;
  // zeroed CMOS: the game waits for Advance to restore factory settings
  if (frame >= cfg.advanceFrame && frame < cfg.advanceFrame + ADVANCE_FRAMES) {
    v |= IN2_ADVANCE;
  }
  if (keys() & BOARD_KEY_COIN) {
    v |= IN2_COIN1;
  }
  return v;
}

uint8_t HAL_HOT_CODE WilliamsBoard::piaRead(uint8_t index, uint8_t reg) {
  if (index == PIA_INPUTS) {
    pia[index].setInputs(in0(), in1());  // per read: Joust's mux follows CB2
  } else {
    pia[index].setInputs(in2(), 0xff);
  }
  return pia[index].read(reg);
}

// 6808 catches up with the 6809: a command must reach the sound PIA at
// its main CPU time, not up to a slice early
void HAL_HOT_CODE WilliamsBoard::syncSound() {
  if (cycles > soundCycles) {
    snd.run(cycles - soundCycles);
    soundCycles = cycles;
  }
}

// Sound command = PIA1 port B pins. A DDR write changes them too: Defender's
// boot sets DDRB over ORB = 0 (power-up sound), 46 cycles after reset, just
// after the 6808 enabled its command IRQ.
void HAL_HOT_CODE WilliamsBoard::piaWrite(uint8_t index, uint8_t reg, uint8_t val) {
  const uint8_t pins = pia[PIA_SYSTEM].outB();
  pia[index].write(reg, val);
  if (pia[PIA_SYSTEM].outB() == pins) {
    return;
  }
  syncSound();
  snd.command(pia[PIA_SYSTEM].outB());
}

void WilliamsBoard::paletteWrite(uint8_t index, uint8_t val) { palette[index & (PENS - 1)] = val; }
uint8_t WilliamsBoard::cmosRead(uint16_t addr) const { return cmos[addr & cfg.cmosMask]; }
void WilliamsBoard::cmosWrite(uint16_t addr, uint8_t val) {
  cmos[addr & cfg.cmosMask] = val | CMOS_HIGH_BITS;
}

uint8_t HAL_HOT_CODE WilliamsBoard::readLow(uint16_t addr) { return ram[addr]; }

uint8_t HAL_HOT_CODE WilliamsBoard::read(uint16_t addr) {
  if (addr < RAM_SIZE) {
    return readLow(addr);
  }
  touched = true;  // I/O: PIA, video counter
  return readHigh(addr);
}

void HAL_HOT_CODE WilliamsBoard::write(uint16_t addr, uint8_t val) {
  touched = true;
  if (addr < RAM_SIZE) {
    ram[addr] = val;  // ROM overlays never block writes
    return;
  }
  writeHigh(addr, val);
}
