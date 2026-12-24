#include "../../catalog.h"
#ifdef GAME_BOSCONIAN

#include "bosconian.h"
#include "../../emulation/z80_step.h"
#include "bosconian_rom.h"
#include "bosconian_gfx.h"
#include "bosconian_cmap.h"
#include "bosconian_stars.h"
#include "bosconian_voice.h"
#include "bosconian_wavetable.h"
#include "bosconian_dipswitches.h"

// frame: 264 lines of 192 CPU cycles (MASTER_CLOCK / 3 / 384 per line, CPU MASTER_CLOCK / 6)
static const uint16_t LINES = 264;
static const int32_t LINE_CYCLES = 192;
static const uint16_t SLICE_LINES = 4;
static const int32_t SLICE_CYCLES = SLICE_LINES * LINE_CYCLES;
static const uint16_t VBLANK_LINE = 240;
static const uint16_t VBLANK_END_LINE = 16;   // first visible line
static const uint16_t SUB2_NMI_LINE_A = 64, SUB2_NMI_LINE_B = 192;
static const int32_t IRQ_ACK_CYCLES = 13;   // IM 1 / RST 38 acknowledge

static const uint8_t MAIN = 0, SUB = 1, SUB2 = 2;

// Wait loops, skipped in whole passes (cycles of a pass, branch taken) that
// end before the next 06xx clock edge and the slice end: the emulated
// outcome is that of stepping them (test_bosconian_map). MAME dasm of
// bos5_1..bos1_7:
//   main 3041: cp (hl) / jr z,$3041              hl = 807c, frame counter
//   main 3143: call 301d / ld a,(807c) / cp c / jr nz,$3143   until 807c = c
//              (301d: ld a,(8bc0) / and a / ret z)
//   main 06fd: ld a,(83ae) / and a / call nz,301d / ld a,(83e4) / and a /
//              jp z,0a53 / ld a,(83ae) / and a / jr nz,$0711 /
//              0711: ld a,(83e0) / cp 3 / jp nc,$06fd   (83ae set: 301d runs, 148)
//   main 0669, 0769: ld a,(807c) / cp $50 / jr c,$     until 807c = $50
//   main 08d7, 0935: the same until $20, $a0
//   main 067a, 05ba: bit n,(hl) / jr nz,$            hl = 8048, until bit n clear
//   main 067e: ld a,(8a09) / and a / jr nz,$067e     until 8a09 = 0
//   sub 1d2a:  ld a,(9100) / cp $10 / jr nz,$1d2a  06xx session done
//   sub 035c:  ld a,(83e1) / inc a / jr z,$035c      until 83e1 != $ff
//   sub 0363:  ld a,(7800) / and a / jr nz,$0363     until 7800 = 0
//   sub2 00a6: jr $                                 until the next NMI
static const uint16_t MAIN_WAIT_FRAME = 0x3041, MAIN_WAIT_FRAME_PASS = 19;
static const uint16_t MAIN_WAIT_TICK = 0x3143, MAIN_WAIT_TICK_PASS = 74;
static const uint16_t MAIN_WAIT_TASKS = 0x06fd, MAIN_WAIT_TASKS_PASS = 108, MAIN_WAIT_TASKS_TICK_PASS = 148;
static const uint16_t MAIN_WAIT_COUNT_A = 0x0669, MAIN_WAIT_COUNT_B = 0x0769, MAIN_WAIT_COUNT_PASS = 32;
static const uint16_t MAIN_WAIT_COUNT_C = 0x08d7, MAIN_WAIT_COUNT_D = 0x0935;
static const uint16_t MAIN_WAIT_BIT2 = 0x067a, MAIN_WAIT_BIT0 = 0x05ba, MAIN_WAIT_BIT_PASS = 24;
static const uint16_t MAIN_WAIT_CLEAR = 0x067e, MAIN_WAIT_CLEAR_PASS = 29;
static const uint16_t SUB_WAIT_06XX = 0x1d2a, SUB_WAIT_06XX_PASS = 32;
static const uint16_t SUB_WAIT_START = 0x035c, SUB_WAIT_START_PASS = 29;
static const uint16_t SUB_WAIT_SHARE = 0x0363, SUB_WAIT_SHARE_PASS = 29;
static const uint16_t SUB2_IDLE = 0x00a6, SUB2_IDLE_PASS = 12;
static const uint16_t RAM_FRAME = 0x807c, RAM_TICK_GATE = 0x8bc0;
static const uint16_t RAM_TASKS_A = 0x83ae, RAM_TASKS_B = 0x83e4, RAM_TASKS_COUNT = 0x83e0;
static const uint16_t RAM_FLAGS = 0x8048, RAM_BUSY = 0x8a09, RAM_START = 0x83e1, SHARE_BUSY = 0x7800;
static const uint8_t TASKS_LIMIT = 3, COUNT_LIMIT = 0x50, COUNT_LIMIT_C = 0x20, COUNT_LIMIT_D = 0xa0, START_WAIT = 0xff;
static const uint8_t N06_DONE = 0x10;

// The sub's main loop scans 16 object slots (8800, 4 bytes each) ~56 times a
// frame, most of them empty; an empty slot is a pass:
//   sub 12c9: ld a,(hl) / and a / jr z,$12e7 / ... / 12e7: 4 x inc hl / djnz $12c9
static const uint16_t SUB_SCAN = 0x12c9, SUB_SCAN_PASS = 60;
static const uint8_t SLOTS_PAGE = 0x88, SLOT_BYTES = 4;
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
static const uint8_t CS_51 = 0x01, CS_50_1 = 0x04, CS_54 = 0x08;   // 06xx_0
static const uint8_t CS_50_2 = 0x01, CS_52 = 0x02;                 // 06xx_1
static const uint8_t CS_50[2] = {CS_50_1, CS_50_2};

// video registers (bosco_map)
static const uint16_t RADAR_ATTR = 0x9800, RADAR_ATTR_END = 0x9810;
static const uint16_t SCROLL_X = 0x9810, SCROLL_Y = 0x9820, STAR_CTRL = 0x9830, STAR_CLR = 0x9840;
static const uint16_t VIDEO_LATCH = 0x9870, VIDEO_LATCH_END = 0x9878;
static const uint8_t LATCH_STARS_A = 4, LATCH_STARS_B = 5;   // videolatch Q4, Q5

// 05xx (starfield_05xx.cpp): LFSR steps per frame before / after the 224
// visible lines of 256 steps, by the Y speed; the X speed shifts the pre count
static const uint16_t LFSR_PERIOD = 65535;
static const uint16_t STAR_LINE = 256, STAR_LINES = 224;
static const uint8_t STAR_PRE_LINES[8] = {22, 23, 22, 23, 19, 20, 20, 22};
static const uint8_t STAR_POST_LINES[8] = {10, 10, 12, 12, 9, 9, 10, 9};
static const int8_t STAR_X_STEPS[8] = {0, 1, 2, 3, -4, -3, -2, -1};
static const uint8_t STAR_X_LIMIT = 224;      // stars only left of the radar
static const uint32_t STAR_POS = 0xffff, STAR_SET_SHIFT = 16, STAR_COLOR_SHIFT = 18;
static const uint16_t STARS = 256;

// video RAM (8000-8fff): radar 000-3ff / attr 800-bff, playfield 400-7ff /
// attr c00-fff; sprites and radar dots in the unused radar bytes
static const uint16_t VRAM_BG = 0x400, VRAM_ATTR = 0x800;
static const uint16_t VRAM_SPRITES = 0x3d4, VRAM_DOTS = 0x3f0;
static const uint8_t RADAR_PITCH = 32;
static const uint8_t ATTR_COLOR = 0x3f, ATTR_FLIPX = 0x40, ATTR_FLIPY = 0x80;
static const uint8_t FIRST_DOT = 4;

// panel
static const int16_t NATIVE_TOP = 16;         // first visible native line
static const int16_t PANEL_SHIFT = -16;       // panel line = native line - 16
static const short PF_STRIPS = 28, HUD_STRIPS = 8;
static const int NATIVE_RADAR = 224;          // radar tilemap's native x (before MAME's shift)
static const uint8_t RADAR_FIRST_COL = 4;     // x 224 shows radar column 224 % 64 / 8

// HUD band: radar tile rows [src, src + rows) to band tile rows from `band`, at panel x
struct HudBlock {
  uint8_t src, rows, band, x;
};
static const HudBlock HUD_BLOCKS[] = {
    {2, 6, 0, 16},    // HI-SCORE, 1UP and 2UP scores
    {8, 4, 0, 96},    // CONDITION, the colored box
    {26, 4, 4, 96},   // lives, ROUND
};
// radar map: native lines 96..207, all 64 columns, at half size
static const int16_t MAP_TOP = 96, MAP_LINES = 112, MAP_COLS = 64;
static const int16_t MAP_X = 176, MAP_Y = 8 * PF_STRIPS + 4;

// bosco_discrete, 52xx channel (CHANL4): DAC 0-4 V, high pass 80 Hz, low
// pass 2400 Hz, gain 0.25, no clipping; then the 10k / 10k final mixer
// with the 54xx channels, on the 54xx's scale (Namco54 OUT_SCALE x MIX_GAIN)
static const double VOICE_VOLT = 40800.0 / 72.0;
static const double NO_CLIP = 100.0;
static const Namco52::Board VOICE_BOARD = {0, 80, 1 / 0.3f, 2400, 1 / 0.9f, 0.25f, -NO_CLIP, NO_CLIP, VOICE_VOLT, 6};
#ifdef LED_PIN
static const uint8_t ALARM_FRAMES = 90;
#endif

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
      bosconian_tiles(bosconian_tiles_blob),
      bosconian_sprites(bosconian_sprites_blob),
      bosconian_dots(bosconian_dots_blob),
      bosconian_cmap_tiles(bosconian_cmap_tiles_blob),
      bosconian_cmap_sprites(bosconian_cmap_sprites_blob),
      bosconian_opaque_tiles(bosconian_opaque_tiles_blob),
      bosconian_bullet_colors(bosconian_bullet_colors_blob),
      bosconian_star_colors(bosconian_star_colors_blob),
      bosconian_stars(bosconian_stars_blob),
      bosconian_voice(bosconian_voice_blob),
      n50{Namco50(bosconian_50xx.data()), Namco50(bosconian_50xx.data())},
      n52(VOICE_BOARD) {
  n52.attach(bosconian_voice.data(), bosconian_voice.size());
  bosconian_rom_cpu1.data();
  bosconian_rom_cpu2.data();
  bosconian_rom_cpu3.data();
  tiles = bosconian_tiles.data();
  spriteGfx = bosconian_sprites.data();
  dots = bosconian_dots.data();
  cmapTiles = bosconian_cmap_tiles.data();
  cmapSprites = bosconian_cmap_sprites.data();
  opaque = bosconian_opaque_tiles.data();
  bulletColors = bosconian_bullet_colors.data();
  starColors = bosconian_star_colors.data();
  stars = bosconian_stars.data();

  // pens a char uses: a char whose used pens are all transparent is skipped
  for (int c = 0; c < 256; c++) {
    uint8_t pens = 0;
    for (int l = 0; l < 8; l++) {
      for (int p = 0; p < 8; p++) {
        pens |= 1 << ((tiles[c][l] >> (2 * p)) & 3);
      }
    }
    tilePens[c] = pens;
  }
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
  n54.hold(true);

  memset(radarAttr, 0, sizeof(radarAttr));
  scrollX = scrollY = starCtrl = videoLatch = 0;
  starClr = true;
  starsOn = false;
  starPhase = starVisible = 0;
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
      }
      subsRunning = on;
      n50[MAIN].hold(!on);
      n54.hold(!on);
      break;
    default:
      break;
  }
}

unsigned char HAL_HOT_CODE bosconian::ioRead(unsigned short Addr) {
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

void HAL_HOT_CODE bosconian::ioWrite(unsigned short Addr, unsigned char Value) {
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
    return;
  }
  if (Addr >= RADAR_ATTR && Addr < RADAR_ATTR_END) {
    radarAttr[Addr - RADAR_ATTR] = Value;
  } else if (Addr == SCROLL_X) {
    scrollX = Value;
  } else if (Addr == SCROLL_Y) {
    scrollY = Value;
  } else if (Addr == STAR_CTRL) {
    starCtrl = Value;
  } else if (Addr == STAR_CLR) {
    starClr = false;   // any write turns the starfield on
  } else if (Addr >= VIDEO_LATCH && Addr < VIDEO_LATCH_END) {
    const uint8_t bit = 1 << (Addr - VIDEO_LATCH);
    videoLatch = (Value & 1) ? (videoLatch | bit) : (videoLatch & ~bit);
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
  if (b == MAIN && (ctrl & CS_54)) {
    n54.write(v, ctrl);
  }
  if (b == SUB && (ctrl & CS_52)) {
    n52.write(v);
#ifdef LED_PIN
    if (v & 0x0f) {
      alarmFrames = ALARM_FRAMES;
    }
#endif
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

// a 06xx after `cycles` of its CPU, after every instruction: edges are rare
inline __attribute__((always_inline)) void bosconian::bus(uint8_t b, int32_t cycles, Z80 &z) {
  busCycle[b] += cycles;
  n50[b].elapse(cycles);
  const uint8_t edges = n06[b].advance(cycles);
  if (edges) {
    busEdges(b, edges, z);
  }
}

// chip select and R/W of the 50xx at the 06xx clock edges, the CPU's NMI
void HAL_HOT_CODE bosconian::busEdges(uint8_t b, uint8_t edges, Z80 &z) {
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

// cycles of the wait loop CPU c is in, 0 when it does work
uint8_t HAL_HOT_CODE bosconian::idlePass(uint8_t c, const Z80 &z) const {
  const uint16_t pc = z.PC.W;
  auto ram = [this](uint16_t a) { return memory[VRAM_OFS + a - VRAM_FIRST]; };   // 8000-8fff
  switch (c) {
    case MAIN:
      if (pc == MAIN_WAIT_FRAME && z.HL.W == RAM_FRAME && ram(RAM_FRAME) == z.AF.B.h) {
        return MAIN_WAIT_FRAME_PASS;
      }
      if (pc == MAIN_WAIT_TICK && !ram(RAM_TICK_GATE) && ram(RAM_FRAME) != z.BC.B.l) {
        return MAIN_WAIT_TICK_PASS;
      }
      if (pc == MAIN_WAIT_TASKS && ram(RAM_TASKS_B) && ram(RAM_TASKS_COUNT) >= TASKS_LIMIT) {
        if (!ram(RAM_TASKS_A)) {
          return MAIN_WAIT_TASKS_PASS;
        }
        return ram(RAM_TICK_GATE) ? 0 : MAIN_WAIT_TASKS_TICK_PASS;
      }
      if ((pc == MAIN_WAIT_COUNT_A || pc == MAIN_WAIT_COUNT_B) && ram(RAM_FRAME) < COUNT_LIMIT) {
        return MAIN_WAIT_COUNT_PASS;
      }
      if ((pc == MAIN_WAIT_COUNT_C && ram(RAM_FRAME) < COUNT_LIMIT_C) ||
          (pc == MAIN_WAIT_COUNT_D && ram(RAM_FRAME) < COUNT_LIMIT_D)) {
        return MAIN_WAIT_COUNT_PASS;
      }
      if (pc == MAIN_WAIT_BIT2 && z.HL.W == RAM_FLAGS && (ram(RAM_FLAGS) & 0x04)) {
        return MAIN_WAIT_BIT_PASS;
      }
      if (pc == MAIN_WAIT_BIT0 && z.HL.W == RAM_FLAGS && (ram(RAM_FLAGS) & 0x01)) {
        return MAIN_WAIT_BIT_PASS;
      }
      if (pc == MAIN_WAIT_CLEAR && ram(RAM_BUSY)) {
        return MAIN_WAIT_CLEAR_PASS;
      }
      return 0;
    case SUB:
      if (pc == SUB_SCAN && z.BC.B.h > 1 && z.HL.B.h == SLOTS_PAGE && !ram(z.HL.W)) {
        return SUB_SCAN_PASS;
      }
      if (pc == SUB_WAIT_06XX && ctrl06[SUB] != N06_DONE) {
        return SUB_WAIT_06XX_PASS;
      }
      if (pc == SUB_WAIT_START && ram(RAM_START) == START_WAIT) {
        return SUB_WAIT_START_PASS;
      }
      return (pc == SUB_WAIT_SHARE && memory[SHARE_OFS + SHARE_BUSY - SHARE_FIRST]) ? SUB_WAIT_SHARE_PASS : 0;
    default:
      return pc == SUB2_IDLE ? SUB2_IDLE_PASS : 0;
  }
}

// Moves the sub's scan over up to `limit` empty slots, all but the last one
// (its djnz falls through); returns how many
int32_t HAL_HOT_CODE bosconian::skipSlots(Z80 &z, int32_t limit) const {
  const uint8_t *slot = memory + VRAM_OFS + z.HL.W - VRAM_FIRST;
  if (limit > z.BC.B.h - 1) {
    limit = z.BC.B.h - 1;
  }
  int32_t n = 0;
  while (n < limit && !slot[n * SLOT_BYTES]) {
    n++;
  }
  z.HL.W += n * SLOT_BYTES;
  z.BC.B.h -= n;
  z.AF.B.h = 0;   // ld a,(hl) / and a
  z.AF.B.l = Z_FLAG | H_FLAG | P_FLAG;
  return n;
}

// Runs a CPU for a slice; the overshoot goes to the next one.
void HAL_HOT_CODE bosconian::runCpu(uint8_t c, int32_t cycles) {
  int32_t left = cycles - debt[c];
  selectCpu(c, maps[c]);
  Z80 &z = cpu[c];
  // the program enters the head of a wait loop by a jump back only; after an
  // interrupt's return to it one pass is stepped
  bool jumpedBack = true;

  while (left > 0) {
    if (c != SUB2 && irqLine[c] && z80IrqReady(z)) {
      IntZ80(&z, INT_RST38);
      left -= IRQ_ACK_CYCLES;
    }

    // a wait loop: the whole passes that end before the slice end and the
    // next 06xx edge; the pass that crosses either is stepped, so the CPU
    // stops and takes its NMI at the cycle it would
    const int32_t pass = jumpedBack ? idlePass(c, z) : 0;
    if (pass) {
      const int32_t edge = c != SUB2 ? n06[c].cyclesToEdge(left + 1) : left + 1;
      int32_t passes = (edge - 1) / pass;
      if (passes > 0) {
        if (z.PC.W == SUB_SCAN && c == SUB) {
          passes = skipSlots(z, passes);
        }
        left -= passes * pass;
        z80EndShadow(z);
        if (c != SUB2) {
          bus(c, passes * pass, z);
        }
        continue;
      }
    }

    const uint16_t pc = z.PC.W;
    const int used = z80StepCycles(z);
    jumpedBack = z.PC.W <= pc;
    left -= used;
    if (c != SUB2) {
      bus(c, used, z);
    }
  }
  debt[c] = -left;
}

void HAL_HOT_CODE bosconian::run_frame() {
  // paced from the first frame: the boot test takes 14 s (848 frames); run
  // unpaced it starves the emulation core's idle task past the watchdog
  game_started = 1;
  for (scanline = 0; scanline < LINES; scanline++) {
    if (scanline == VBLANK_END_LINE) {
      starsVblankEnd();
    }
    if (scanline == VBLANK_LINE) {
      starsDraw();
      publishVideo();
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
    n50[MAIN].sync();
    n50[SUB].sync();
  }
}

// MAME screen_vblank_bosco: speeds, sets and _STARCLR take effect at the
// end of the vblank; _STARCLR also reloads the seed
void bosconian::starsVblankEnd() {
  const uint8_t sx = starCtrl & 7, sy = (starCtrl >> 3) & 7;
  starPre = (uint16_t)(STAR_PRE_LINES[sy] * STAR_LINE + STAR_X_STEPS[sx]);
  starPost = (uint16_t)(STAR_POST_LINES[sy] * STAR_LINE);
  starSet[0] = (videoLatch >> LATCH_STARS_A) & 1;
  starSet[1] = ((videoLatch >> LATCH_STARS_B) & 1) | 2;
  starsOn = !starClr;
  if (!starsOn) {
    starPhase = 0;
  }
}

// MAME draw_starfield, once per frame: the LFSR runs through the frame
void bosconian::starsDraw() {
  if (!starsOn) {
    return;
  }
  starVisible = (uint16_t)((starPhase + starPre) % LFSR_PERIOD);
  starPhase = (uint16_t)((starVisible + (uint32_t)STAR_LINES * STAR_LINE + starPost) % LFSR_PERIOD);
}

// the render input at the vblank, as screen_update reads it
void bosconian::publishVideo() {
  const uint8_t *vram = memory + VRAM_OFS;
  vblank.publish([&](VideoState &v) {
    memcpy(v.bg, vram + VRAM_BG, sizeof(v.bg));
    memcpy(v.bgAttr, vram + VRAM_ATTR + VRAM_BG, sizeof(v.bgAttr));
    for (uint8_t r = 0; r < RADAR_ROWS; r++) {
      memcpy(v.radar[r], vram + r * RADAR_PITCH, RADAR_COLS);
      memcpy(v.radarAttr[r], vram + VRAM_ATTR + r * RADAR_PITCH, RADAR_COLS);
    }
    memcpy(v.spr, vram + VRAM_SPRITES, SPRITE_BYTES);
    memcpy(v.spr2, vram + VRAM_ATTR + VRAM_SPRITES, SPRITE_BYTES);
    memcpy(v.dotX, vram + VRAM_DOTS, DOTS);
    memcpy(v.dotY, vram + VRAM_ATTR + VRAM_DOTS, DOTS);
    memcpy(v.dotAttr, radarAttr, DOTS);
    v.scrollX = scrollX;
    v.scrollY = scrollY;
    v.starsOn = starsOn;
    v.starSet[0] = starSet[0];
    v.starSet[1] = starSet[1];
    v.starVisible = starVisible;
  });
}

void bosconian::prepare_frame() {
  vblank.read(video);
  listStars();
}

// the stars of the active sets in the crop, by line: star k shows at step
// k - starVisible of the 224 x 256 visible steps
void bosconian::listStars() {
  starCount = 0;
  if (!video.starsOn) {
    return;
  }
  for (int i = 0; i < STARS && starCount < MAX_STARS; i++) {
    const uint32_t st = stars[i];
    const uint8_t set = (st >> STAR_SET_SHIFT) & 3;
    const uint8_t color = st >> STAR_COLOR_SHIFT;
    if ((set != video.starSet[0] && set != video.starSet[1]) || !color) {
      continue;
    }
    const uint32_t d = ((st & STAR_POS) + LFSR_PERIOD - video.starVisible) % LFSR_PERIOD;
    if (d >= (uint32_t)STAR_LINES * STAR_LINE) {
      continue;
    }
    const int nx = d % STAR_LINE;
    if (nx >= STAR_X_LIMIT) {
      continue;
    }
    starList[starCount++] = {(int16_t)nx, (int16_t)(d / STAR_LINE + NATIVE_TOP + PANEL_SHIFT),
                             starColors[color]};
  }
}

void bosconian::drawStars(blit::Strip &s, int ny0) const {
  for (uint8_t i = 0; i < starCount; i++) {
    const int l = starList[i].y - s.top;
    if (l >= 0 && l < blit::LINES) {
      s.pixels[l * s.width + starList[i].x] = starList[i].color;
    }
  }
}

// 6 sprites, under the playfield tiles; pens with lookup 0x0f transparent
void bosconian::drawSprites(blit::Strip &s) const {
  for (uint8_t o = 0; o < SPRITE_BYTES; o += 2) {
    const uint8_t code = video.spr[o] >> 2;
    const uint8_t flip = ((video.spr[o] & 1) ? FLIP_PIXELS : 0) | ((video.spr[o] & 2) ? FLIP_ROWS : 0);
    const int sx = video.spr[o + 1] - 2;
    const int sy = 240 - video.spr2[o] + PANEL_SHIFT;
    if (sy + 16 <= s.top || sy >= s.top + blit::LINES) {
      continue;
    }
    const uint8_t color = video.spr2[o + 1] & ATTR_COLOR;
    const blit::Cells<uint16_t> cell = {spriteGfx[code], 16, 16};
    blit::draw(s, cell, sx, sy, flip, cmapSprites[color], opaque[color]);
  }
}

// tile flip: TILE_FLIPYX(attr >> 6) ^ TILE_FLIPX
static uint8_t tileFlip(uint8_t attr) {
  return ((attr & ATTR_FLIPX) ? 0 : FLIP_PIXELS) | ((attr & ATTR_FLIPY) ? FLIP_ROWS : 0);
}

// the scrolling 32 x 32 playfield: screen (x, y) shows tilemap (x + scroll x, y + scroll y)
void bosconian::drawBg(blit::Strip &s, int ny0) const {
  const int ty0 = ny0 + video.scrollY;
  const int tx0 = video.scrollX;
  for (int r = 0; r < 2; r++) {
    const int row = ((ty0 >> 3) + r) & 31;
    const int py = (ty0 & ~7) + 8 * r - video.scrollY + PANEL_SHIFT;
    for (int c = 0; c <= PF_W / 8; c++) {
      const int col = ((tx0 >> 3) + c) & 31;
      const int idx = row * 32 + col;
      const uint8_t code = video.bg[idx], attr = video.bgAttr[idx];
      const uint8_t color = attr & ATTR_COLOR;
      if (!(tilePens[code] & opaque[color])) {
        continue;
      }
      const int px = (tx0 & ~7) + 8 * c - video.scrollX;
      const blit::Cells<uint16_t> cell = {tiles[code], 8, 8};
      blit::draw(s, cell, px, py, tileFlip(attr), cmapTiles[color], opaque[color]);
    }
  }
}

// the radar's text: 8 x 32 tiles at native x 224.., repeated every 64
// pixels (column 4 first); band tile row `band` of the HUD blocks
void bosconian::drawHud(blit::Strip &s, int band) const {
  for (const HudBlock &b : HUD_BLOCKS) {
    if (band < b.band || band >= b.band + b.rows) {
      continue;
    }
    const int row = b.src + band - b.band;
    for (int j = 0; j < RADAR_COLS; j++) {
      const int col = (RADAR_FIRST_COL + j) & (RADAR_COLS - 1);
      const uint8_t code = video.radar[row][col], attr = video.radarAttr[row][col];
      const uint8_t color = attr & ATTR_COLOR;
      const blit::Cells<uint16_t> cell = {tiles[code], 8, 8};
      blit::draw(s, cell, b.x + 8 * j, s.top, tileFlip(attr), cmapTiles[color], opaque[color]);
    }
  }
}

// the radar map at half size: every second pixel of every second line
void bosconian::drawMap(blit::Strip &s) const {
  for (int l = 0; l < blit::LINES; l++) {
    const int my = s.top + l - MAP_Y;
    if (my < 0 || my >= MAP_LINES / 2) {
      continue;
    }
    const int ny = MAP_TOP + 2 * my;
    uint16_t *dst = s.pixels + l * s.width + MAP_X;
    for (int mx = 0; mx < MAP_COLS / 2; mx++) {
      const int rx = 2 * mx;
      const int col = (RADAR_FIRST_COL + (rx >> 3)) & (RADAR_COLS - 1);
      const uint8_t code = video.radar[ny >> 3][col], attr = video.radarAttr[ny >> 3][col];
      const uint8_t flip = tileFlip(attr), color = attr & ATTR_COLOR;
      const int y = (flip & FLIP_ROWS) ? 7 - (ny & 7) : ny & 7;
      const int x = (flip & FLIP_PIXELS) ? 7 - (rx & 7) : rx & 7;
      const uint8_t pen = (tiles[code][y] >> (2 * x)) & 3;
      if (opaque[color] & (1 << pen)) {
        dst[mx] = cmapTiles[color][pen];
      }
    }
  }
}

// shots (playfield strips) or radar dots (map: position halved, size
// kept): 4 x 4, drawn flipped both ways on the upright screen
void bosconian::drawDots(blit::Strip &s, bool radar) const {
  for (uint8_t o = FIRST_DOT; o < DOTS; o++) {
    const uint8_t attr = video.dotAttr[o];
    const int nx = video.dotX[o] + ((~attr & 1) << 8) - 2;
    const int ny = 251 - video.dotY[o];
    int x0 = 0, y0 = ny + PANEL_SHIFT;
    if (radar) {
      if (nx < NATIVE_RADAR || ny < MAP_TOP || ny >= MAP_TOP + MAP_LINES) {
        continue;
      }
      x0 = MAP_X + ((nx - NATIVE_RADAR) >> 1);
      y0 = MAP_Y + ((ny - MAP_TOP) >> 1);
    }
    if (y0 + 4 <= s.top || y0 >= s.top + blit::LINES) {
      continue;
    }
    const unsigned char *shape = dots[((attr & 0x0e) >> 1) ^ 7];
    for (int y = 0; y < 4; y++) {
      const int l = y0 + y - s.top;
      if (l < 0 || l >= blit::LINES || (radar && y0 + y >= MAP_Y + MAP_LINES / 2)) {
        continue;
      }
      for (int x = 0; x < 4; x++) {
        const uint8_t pen = shape[(3 - y) * 4 + (3 - x)];
        const int px = radar ? x0 + x : nx + x;
        const int end = radar ? MAP_X + MAP_COLS / 2 : NATIVE_RADAR;
        if (pen < 4 && px >= 0 && px < end) {
          s.pixels[l * s.width + px] = bulletColors[pen];
        }
      }
    }
  }
}

void bosconian::render_row(short row) {
  memset(frame_buffer, 0, renderBuffer());
  if (row < 0 || row >= PF_STRIPS + HUD_STRIPS) {
    return;
  }
  blit::Strip s(frame_buffer, PF_W, blit::LINES * row);
  if (row < PF_STRIPS) {
    const int ny0 = row * blit::LINES + NATIVE_TOP;
    drawStars(s, ny0);
    drawSprites(s);
    drawBg(s, ny0);
    drawDots(s, false);
    return;
  }
  drawHud(s, row - PF_STRIPS);
  drawMap(s);
  drawDots(s, true);
}

// WSG, 54xx noise and 52xx speech, clipped
void bosconian::renderAudio(int16_t *out, int n) {
  wsg.render(soundregs, bosconian_wavetable, out, n);
  for (int i = 0; i < n; i++) {
    out[i] = audioClamp(out[i] + n54.render(), AUDIO_MAX);
  }
  n52.add(out, n);
  audioClampAll(out, n, AUDIO_MAX);
}

#ifdef LED_PIN
// logo colors: red letters, blue frame, yellow highlights
static const CRGB LOGO_RED = CRGB(0xc50f29), LOGO_BLUE = CRGB(0x031b93), LOGO_YELLOW = CRGB(0xfdc887);
const CRGB bosconian::MENU_LEDS[NUM_LEDS] = {LOGO_BLUE, LOGO_RED, LOGO_RED, LOGO_YELLOW, LOGO_RED, LOGO_RED, LOGO_BLUE};

// red while the 52xx speaks ("Alert, alert!", "Condition red!", ...)
void bosconian::gameLeds(CRGB *leds) {
  const bool flash = alarmFrames != 0;
  if (flash) {
    alarmFrames--;
  }
  ledSolidIf(leds, flash, LOGO_RED, MENU_LEDS);
}
#endif

#endif // GAME_BOSCONIAN
