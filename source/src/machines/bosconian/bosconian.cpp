#include "../../catalog.h"
#ifdef GAME_BOSCONIAN

#include "bosconian.h"
#include "../../emulation/z80_step.h"
#include "bosconian_rom.h"
#include "bosconian_dipswitches.h"

// frame: 264 lines of 192 CPU cycles (MASTER_CLOCK / 3 / 384 per line, CPU MASTER_CLOCK / 6)
static const uint16_t LINES = 264;
static const int32_t LINE_CYCLES = 192;
static const uint16_t SLICE_LINES = 4;
static const int32_t SLICE_CYCLES = SLICE_LINES * LINE_CYCLES;
static const uint16_t VBLANK_LINE = 240;
static const uint16_t SUB2_NMI_LINE_A = 64, SUB2_NMI_LINE_B = 192;
static const int32_t IRQ_ACK_CYCLES = 13;   // IM 1 / RST 38 acknowledge

static const uint8_t MAIN = 0, SUB = 1, SUB2 = 2;
static const uint16_t ROM_SIZE[3] = {0x4000, 0x2000, 0x1000};

// address map
static const uint16_t DSW_FIRST = 0x6800, DSW_END = 0x6808;
static const uint16_t WSG_FIRST = 0x6800, WSG_END = 0x6820;
static const uint16_t LATCH_FIRST = 0x6820, LATCH_END = 0x6828;
static const uint16_t N06_0_DATA = 0x7000, N06_0_CTRL = 0x7100;
static const uint16_t N06_1_DATA = 0x9000, N06_1_CTRL = 0x9100;
static const uint16_t N06_PAGE_MASK = 0xff00;
static const uint16_t SHARE_FIRST = 0x7800, SHARE_LAST = 0x7fff;
static const uint16_t VRAM_FIRST = 0x8000, VRAM_LAST = 0x8fff;
static const uint16_t ROM_END = 0x4000;

// misclatch (6820-6827, data bit 0)
static const uint8_t LATCH_IRQ1 = 0, LATCH_IRQ2 = 1, LATCH_NMION = 2, LATCH_RESET = 3;

// 06xx control: b0-3 chip selects, b4 read, b5-7 clock
static const uint8_t N06_READ = 0x10;
static const uint8_t CS_51 = 0x01, CS_50_1 = 0x04;   // 06xx_0
static const uint8_t CS_50_2 = 0x01;                 // 06xx_1
static const uint8_t CS_50[2] = {CS_50_1, CS_50_2};

// 51xx ports (MAME input_callback): IN0 = sticks, IN1 = buttons and coins
static const uint8_t STICK_UP = 0x01, STICK_RIGHT = 0x02, STICK_DOWN = 0x04, STICK_LEFT = 0x08;
static const uint8_t IN1_FIRE1 = 0x01, IN1_START1 = 0x04;   // port 2
static const uint8_t IN1_COIN1 = 0x01;                      // port 3
static const uint8_t NIBBLE = 0x0f;

bosconian::bosconian()
    : bosconian_rom_cpu1(bosconian_rom_cpu1_blob),
      bosconian_rom_cpu2(bosconian_rom_cpu2_blob),
      bosconian_rom_cpu3(bosconian_rom_cpu3_blob),
      bosconian_50xx(bosconian_50xx_blob),
      n50{Namco50(bosconian_50xx.data()), Namco50(bosconian_50xx.data())} {
  bosconian_rom_cpu1.data();
  bosconian_rom_cpu2.data();
  bosconian_rom_cpu3.data();
}

// Every CPU has its ROM at 0000 and the same RAM at 7800-7fff and
// 8000-8fff; the rest is I/O.
void bosconian::start() {
  const unsigned char *rom[CPUS] = {bosconian_rom_cpu1.data(), bosconian_rom_cpu2.data(),
                                    bosconian_rom_cpu3.data()};
  for (uint8_t c = 0; c < CPUS; c++) {
    maps[c].mapRead(0x0000, ROM_SIZE[c] - 1, rom[c]);
    maps[c].mapRead(SHARE_FIRST, SHARE_LAST, memory + SHARE_OFS);
    maps[c].mapWrite(SHARE_FIRST, SHARE_LAST, memory + SHARE_OFS);
    maps[c].mapRead(VRAM_FIRST, VRAM_LAST, memory + VRAM_OFS);
    maps[c].mapWrite(VRAM_FIRST, VRAM_LAST, memory + VRAM_OFS);
  }
  selectCpu(MAIN, maps[MAIN]);
}

// power on: the latch holds the subs, the 50xx_1, 51xx and 54xx in reset;
// the 50xx_2 runs (its reset comes from the never written video latch b7)
void bosconian::reset() {
  mappedZ80::reset();
  for (uint8_t c = 0; c < CPUS; c++) {
    debt[c] = 0;
  }
  irqLine[MAIN] = irqLine[SUB] = false;
  subsRunning = false;
  sub2Nmi = false;
  for (uint8_t b = 0; b < BUSES; b++) {
    n06[b].stop();
    ctrl06[b] = 0;
    busCycle[b] = 0;
  }
  n50[MAIN].hold(true);
  n50[SUB].hold(true);
  n50[SUB].hold(false);
  n51.reset();
}

void bosconian::latchWrite(uint8_t bit, bool on) {
  switch (bit) {
    case LATCH_IRQ1:
    case LATCH_IRQ2:
      irq_enable[bit] = on;
      if (!on) {
        irqLine[bit] = false;   // clearing the mask acknowledges the IRQ
      }
      break;
    case LATCH_NMION:
      sub2Nmi = !on;
      break;
    case LATCH_RESET:
      if (on && !subsRunning) {
        ResetZ80(&cpu[SUB]);
        ResetZ80(&cpu[SUB2]);
        debt[SUB] = debt[SUB2] = 0;
        n51.reset();
        game_started = 1;   // the boot test is over, attract mode starts
      }
      subsRunning = on;
      n50[MAIN].hold(!on);
      break;
    default:
      break;
  }
}

unsigned char bosconian::ioRead(unsigned short Addr) {
  if (Addr >= DSW_FIRST && Addr < DSW_END) {
    const uint8_t bit = Addr - DSW_FIRST;
    const uint8_t dswa = BOSCONIAN_DIP_A | (input->demoSoundsOff() ? BOSCONIAN_DIP_DEMO_SOUNDS_OFF : 0);
    return ((BOSCONIAN_DIP_B >> bit) & 1) | (((dswa >> bit) & 1) << 1);
  }
  if ((Addr & N06_PAGE_MASK) == N06_0_DATA) {
    return busRead(MAIN);
  }
  if ((Addr & N06_PAGE_MASK) == N06_1_DATA) {
    return busRead(SUB);
  }
  if (Addr == N06_0_CTRL) {
    return ctrl06[MAIN];
  }
  if (Addr == N06_1_CTRL) {
    return ctrl06[SUB];
  }
  return 0x00;   // unmapped, and ROM space past a CPU's ROM (MAME)
}

void bosconian::ioWrite(unsigned short Addr, unsigned char Value) {
  if (Addr < ROM_END) {
    return;
  }
  if (Addr >= WSG_FIRST && Addr < WSG_END) {
    soundregs[Addr - WSG_FIRST] = Value & NIBBLE;
    return;
  }
  if (Addr >= LATCH_FIRST && Addr < LATCH_END) {
    latchWrite(Addr - LATCH_FIRST, Value & 1);
    return;
  }
  if ((Addr & N06_PAGE_MASK) == N06_0_DATA) {
    busWrite(MAIN, Value);
    return;
  }
  if ((Addr & N06_PAGE_MASK) == N06_1_DATA) {
    busWrite(SUB, Value);
    return;
  }
  if (Addr == N06_0_CTRL) {
    busCtrl(MAIN, Value);
    return;
  }
  if (Addr == N06_1_CTRL) {
    busCtrl(SUB, Value);
  }
}

// the 51xx's four input nibbles, active low
void bosconian::ports51(uint8_t port[4]) const {
  const unsigned int keys = input->buttons_get();
  uint8_t stick = NIBBLE;
  if (keys & BUTTON_UP) {
    stick &= ~STICK_UP;
  }
  if (keys & BUTTON_RIGHT) {
    stick &= ~STICK_RIGHT;
  }
  if (keys & BUTTON_DOWN) {
    stick &= ~STICK_DOWN;
  }
  if (keys & BUTTON_LEFT) {
    stick &= ~STICK_LEFT;
  }

  uint8_t in1lo = NIBBLE, in1hi = NIBBLE;
  if (keys & BUTTON_FIRE) {
    in1lo &= ~IN1_FIRE1;
  }
  if (keys & BUTTON_START) {
    in1lo &= ~IN1_START1;
  }
  if (keys & BUTTON_COIN) {
    in1hi &= ~IN1_COIN1;
  }
  port[0] = stick;
  port[1] = NIBBLE;   // player 2 stick
  port[2] = in1lo;
  port[3] = in1hi;
}

uint8_t bosconian::busRead(uint8_t b) {
  const uint8_t ctrl = ctrl06[b];
  if (!(ctrl & N06_READ)) {
    return 0;   // read in write mode
  }
  uint8_t r = 0xff;
  if (ctrl & CS_50[b]) {
    r &= n50[b].read();
  }
  if (b == MAIN && (ctrl & CS_51)) {
    uint8_t port[4];
    ports51(port);
    r &= n51.read(port);
  }
  return r;
}

void bosconian::busWrite(uint8_t b, uint8_t v) {
  const uint8_t ctrl = ctrl06[b];
  if (ctrl & N06_READ) {
    return;   // write in read mode
  }
  if (ctrl & CS_50[b]) {
    n50[b].write(v);
  }
  if (b == MAIN && (ctrl & CS_51)) {
    n51.write(v);
  }
}

void bosconian::busCtrl(uint8_t b, uint8_t v) {
  ctrl06[b] = v;
  n06[b].ctrlWrite(v, n06[b].toNextTick(busCycle[b]));
  n50[b].select(false);
  if (b == MAIN && (v & N06_READ)) {
    n51.startRead();
  }
}

// a 06xx after `cycles` of its CPU: the 50xx's time, chip select and R/W
// at the clock edges, the CPU's NMI
void bosconian::bus(uint8_t b, int32_t cycles, Z80 &z) {
  busCycle[b] += cycles;
  n50[b].elapse(cycles);
  const uint8_t edges = n06[b].advance(cycles);
  if (!edges) {
    return;
  }
  if (edges & Namco06Timer::FALL) {
    n50[b].setRw((ctrl06[b] & N06_READ) ? Namco50::READ : Namco50::WRITE);
    n50[b].select(ctrl06[b] & CS_50[b]);
  }
  if (edges & Namco06Timer::RISE) {
    n50[b].select(false);
  }
  if (edges & Namco06Timer::NMI) {
    IntZ80(&z, INT_NMI);
  }
}

// Runs a CPU for a slice; the overshoot goes to the next one.
void bosconian::runCpu(uint8_t c, int32_t cycles) {
  int32_t left = cycles - debt[c];
  selectCpu(c, maps[c]);
  Z80 &z = cpu[c];

  while (left > 0) {
    if (c != SUB2 && irqLine[c] && z80IrqReady(z)) {
      IntZ80(&z, INT_RST38);
      left -= IRQ_ACK_CYCLES;
    }
    const int used = z80StepCycles(z);
    left -= used;
    if (c != SUB2) {
      bus(c, used, z);
    }
  }
  debt[c] = -left;
}

void bosconian::run_frame() {
  for (scanline = 0; scanline < LINES; scanline++) {
    if (scanline == VBLANK_LINE) {
      irqLine[MAIN] = irq_enable[LATCH_IRQ1];
      irqLine[SUB] = irq_enable[LATCH_IRQ2];
    }
    if ((scanline == SUB2_NMI_LINE_A || scanline == SUB2_NMI_LINE_B) && sub2Nmi && subsRunning) {
      selectCpu(SUB2, maps[SUB2]);
      IntZ80(&cpu[SUB2], INT_NMI);
    }
    if (scanline % SLICE_LINES) {
      continue;
    }

    runCpu(MAIN, SLICE_CYCLES);
    if (subsRunning) {
      runCpu(SUB, SLICE_CYCLES);
      runCpu(SUB2, SLICE_CYCLES);
    } else {
      // held in reset: the sub's 06xx clock and the 50xx_2 run on
      busCycle[SUB] += SLICE_CYCLES;
      n50[SUB].elapse(SLICE_CYCLES);
    }
  }
}

void bosconian::prepare_frame() {
}

void bosconian::render_row(short row) {
  memset(frame_buffer, 0, renderBuffer());
}

#ifdef LED_PIN
const CRGB bosconian::MENU_LEDS[NUM_LEDS] = {LED_RED, LED_BLUE, LED_YELLOW, LED_RED, LED_YELLOW, LED_BLUE, LED_RED};
#endif

#endif // GAME_BOSCONIAN
