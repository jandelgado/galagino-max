// ============================================================================
// machines/docastle/docastle.cpp
//
// Mr. Do's Castle (Universal 1983), MAME 0.289 universal/docastle.cpp.
// Main and slave Z80 run in lockstep, one instruction at a time, the one
// behind in cycles first: the latch handshake needs it (both CPUs LDIR
// through the latch, a byte every 21 cycles).
// ============================================================================
#include "../../catalog.h"
#if defined(GAME_DOCASTLE) || defined(GAME_DORUNRUN) || defined(GAME_DOWILD) || defined(GAME_JJACK)

#include "docastle.h"
#include "../../emulation/input.h"
#include "../../emulation/audio_mix.h"
#ifdef GAME_DOCASTLE
#include "docastle_main_rom.h"
#include "docastle_slave_rom.h"
#include "docastle_tiles.h"
#include "docastle_sprites.h"
#include "docastle_palette.h"
#endif
#include "../../emulation/z80_step.h"

static const uint8_t MAIN_CPU = 0, SLAVE_CPU = 1;

// Address maps that differ between docastle_map(2) and dorunrun_map(2).
// Main RAM is 0x1800 bytes followed by 0x200 bytes sprite RAM.
const docastle::BusMap docastle::BUS[] = {
    {0x8000, 0x9800, 0xe000, 0xa000, 0xe000},  // DOCASTLE_MAP: ROM 0000-7fff
    {0x2000, 0x3800, 0xb800, 0xe000, 0xa000},  // DORUNRUN_MAP: ROM 0000-1fff, 4000-9fff
};
static const uint16_t RAM_BYTES = 0x1800;
static const uint16_t SPRITE_BYTES_MAP = 0x200;
static const uint16_t LATCH = 0xa000;       // main a000-a7ff (dorunrun a000-a008)
static const uint16_t LATCH_PAGE = 0xf800;  // 2 KB latch decode
static const uint16_t SOUND_PAGE = 0xf000;
static const uint16_t VIDEO_BASE = 0xb000;  // b000-b7ff, docastle: mirror b800-bfff
static const uint16_t VIDEO_BYTES = 0x0800;

// main ROM (romconv stores dorunrun's 0000-1fff + 4000-9fff without the gap)
static const uint16_t DOCASTLE_ROM_END = 0x8000;
static const uint16_t DORUNRUN_ROM_LOW_END = 0x2000;
static const uint16_t DORUNRUN_ROM_HIGH = 0x4000;
static const uint16_t DORUNRUN_ROM_HIGH_END = 0xa000;

// sub_map
static const uint16_t SLAVE_ROM_END = 0x4000;
static const uint16_t SLAVE_RAM = 0x8000;
static const uint16_t SLAVE_RAM_END = 0x8800;
static const uint16_t INPUTS = 0xc000;  // c000-c007, c080-c087
static const uint16_t INPUT_MASK = 0xff78;

// CRTC (table at main 0x0017): 32 rows of 8 lines + 8 adjust = 264 lines,
// 312 pixel clocks (9.828 MHz / 2) a line: 254 cycles of the 4 MHz Z80s.
static const int LINES = 264;
static const int LINE_CYCLES = 254;
static const int VBLANK_LINE = 192;  // MAME screen_update
static const int VSYNC_LINE = 224;   // R7 = 28 rows: main IRQ0
// slave IRQ on each rising edge of MA6 at hsync (docastle_tint): MA =
// 0x80 + 32 * row + 34 (R13, R1, R2) has bit 6 rising at rows 1, 5, .. 29
static const int SLAVE_IRQ_FIRST = 8;
static const int SLAVE_IRQ_PERIOD = 32;

// SN76489A READY is low for 32 chip clocks after a write: slave WAIT
static const int SN_WAIT_CYCLES = 32;

static const uint8_t SLAVE_IRQS_FRAME = 8;  // Variant::slaveIrqCountRam

static const uint8_t OP_ED = 0xed, OP_LDI = 0xa0, OP_LDIR = 0xb0;

// TMS1025 ports by select (read_port1..7 callbacks), active low
static const uint8_t SEL_DSW2 = 1, SEL_DSW1 = 2, SEL_JOYS = 3, SEL_BUTTONS = 5, SEL_SYSTEM = 7;
static const uint8_t JOY_RIGHT = 0x01, JOY_UP = 0x02, JOY_LEFT = 0x04, JOY_DOWN = 0x08;
static const uint8_t BTN_FIRE = 0x01, BTN_BUTTON2 = 0x02, BTN_START1 = 0x08;
static const uint8_t SYS_COIN1 = 0x20;
static const uint8_t COIN_PULSE_FRAMES = 5;  // accepted: 1-10

// panel layout, see docastle.h
static const int FIRST_STRIP = 3;   // ROT270: strips 3-32 show native x 247..8
static const int LAST_STRIP = 32;
static const int ROT0_FIRST_STRIP = 6;  // ROT0: strips 6-29 show native y 0..191
static const int ROT0_LAST_STRIP = 29;
static const int ROT0_X0 = 8;           // native x of panel column 0
static const int COL_OFFSET = 16;
static const int SCREEN_H = 192;    // native visible y
static const int TILE_ROW0 = 4;     // tilemap scrolldy -32
static const int TILE_COLS = 32;
static const int SPRITE_Y_OFS = 32;
static const uint8_t SPRITE_FLIPX = 0x40, SPRITE_FLIPY = 0x80, SPRITE_COLOR = 0x1f;
static const uint8_t TILE_CODE_HI = 0x20, TILE_COLOR = 0x1f;
static const uint8_t PEN_FG = 8, PEN_MASK = 15;

static const uint8_t STATE_CREDIT = 1;  // Variant::gameStateRam

#ifdef GAME_DOCASTLE
// idle loops (ROM disassembly), left only by an IRQ
static const uint16_t DOCASTLE_MAIN_IDLE_PC = 0x08d0;   // ei / jr $08d0
static const uint16_t DOCASTLE_MAIN_POLL_PC = 0x09b6;   // ei / ld a,($95f2) / and $04 / jr nz,$09b6
static const uint16_t DOCASTLE_RAM_MAIN_POLL = 0x95f2 - 0x8000;
static const uint8_t DOCASTLE_MAIN_POLL_BIT = 0x04;
static const uint16_t DOCASTLE_SLAVE_IDLE_PC = 0x0213;  // ei / ld hl,$8050 / ld a,(hl) / cp $08 / jr c,$0213
static const uint16_t DOCASTLE_RAM_SLAVE_IRQS = 0x8050 - SLAVE_RAM;  // slave IRQ count, 8 a frame
// game state (0 attract, 1 credit, 4 playing), from MAME RAM diffs
static const uint16_t DOCASTLE_RAM_GAME_STATE = 0x9249 - 0x8000;

docastle::docastle()
  : docastle({docastle_main_rom_blob, docastle_slave_rom_blob, docastle_tiles_blob,
              docastle_sprites_blob, docastle_palette},
             Variant{DOCASTLE_MAP, ROT270, TILE_PENS_HIGH_FRONT,
                     DOCASTLE_MAIN_IDLE_PC, DOCASTLE_MAIN_POLL_PC, DOCASTLE_RAM_MAIN_POLL,
                     DOCASTLE_MAIN_POLL_BIT, DOCASTLE_SLAVE_IDLE_PC, DOCASTLE_RAM_SLAVE_IRQS,
                     DOCASTLE_RAM_GAME_STATE, DOCASTLE_DSW1, DOCASTLE_DSW2, false}) {}
#endif

docastle::docastle(const Roms &r, const Variant &v)
  : main_rom_asset(r.main), slave_rom_asset(r.slave), tiles_asset(r.tiles),
    sprites_asset(r.sprites), variant(v), bus(BUS[v.map]), palette(r.palette) {
  main_rom = main_rom_asset.data();
  slave_rom = slave_rom_asset.data();
  tiles = tiles_asset.data();
  sprite_gfx = sprites_asset.data();
  fg_high = variant.tileFront == TILE_PENS_HIGH_FRONT;
}

void docastle::reset() {
  machineBase::reset();
  latch = 0;
  main_wait = latch_fresh = slave_nmi = main_irq = slave_irq = false;
  main_carry = slave_carry = 0;
  mux_select = 0;
  mux_data = 0;
  coin_last = false;
  coin_frames = 0;
}

// ROMs, RAM and video RAM (and docastle's mirror) through the maps. The
// latch, inputs, sound and the page holding the sprite RAM (half of it
// unused) are left for ioRead / ioWrite.
void docastle::mapMain() {
  Z80Map &main = maps[MAIN_CPU];
  const uint16_t ram = bus.mainRam;
  if (variant.map == DOCASTLE_MAP) {
    main.mapRead(0x0000, DOCASTLE_ROM_END - 1, main_rom);
    main.mapRead(VIDEO_BASE + VIDEO_BYTES, VIDEO_BASE + 2 * VIDEO_BYTES - 1, memory + DOCASTLE_MEM_VIDEO);
    main.mapWrite(VIDEO_BASE + VIDEO_BYTES, VIDEO_BASE + 2 * VIDEO_BYTES - 1, memory + DOCASTLE_MEM_VIDEO);
  } else {
    main.mapRead(0x0000, DORUNRUN_ROM_LOW_END - 1, main_rom);
    main.mapRead(DORUNRUN_ROM_HIGH, DORUNRUN_ROM_HIGH_END - 1, main_rom + DORUNRUN_ROM_LOW_END);
  }
  main.mapRead(ram, ram + RAM_BYTES - 1, memory + DOCASTLE_MEM_MAIN_RAM);
  main.mapWrite(ram, ram + RAM_BYTES - 1, memory + DOCASTLE_MEM_MAIN_RAM);
  main.mapRead(VIDEO_BASE, VIDEO_BASE + VIDEO_BYTES - 1, memory + DOCASTLE_MEM_VIDEO);
  main.mapWrite(VIDEO_BASE, VIDEO_BASE + VIDEO_BYTES - 1, memory + DOCASTLE_MEM_VIDEO);
}

void docastle::start() {
  mapMain();

  Z80Map &slave = maps[SLAVE_CPU];
  slave.mapRead(0x0000, SLAVE_ROM_END - 1, slave_rom);
  slave.mapRead(SLAVE_RAM, SLAVE_RAM_END - 1, memory + DOCASTLE_MEM_SLAVE_RAM);
  slave.mapWrite(SLAVE_RAM, SLAVE_RAM_END - 1, memory + DOCASTLE_MEM_SLAVE_RAM);

  selectCpu(MAIN_CPU, maps[MAIN_CPU]);
}

// ── CPUs ──

unsigned char GAME_IRAM docastle::ioRead(unsigned short Addr) {
  if (current_cpu == SLAVE_CPU) {
    if ((Addr & LATCH_PAGE) == bus.slaveLatch) {
      main_wait = false;  // sub_from_main_r
      return latch;
    }
    if ((Addr & INPUT_MASK) == INPUTS) {
      return readInputs(Addr & 0xff);
    }
    return 0xff;
  }

  const uint16_t sprites = bus.mainSprites;
  if (Addr >= sprites && Addr < sprites + SPRITE_BYTES_MAP) {
    return memory[DOCASTLE_MEM_SPRITES + (Addr - sprites)];
  }
  if ((Addr & LATCH_PAGE) == LATCH) {
    latch_fresh = false;  // the WAIT part runs before the step, latchReadBlocks()
    return latch;
  }
  return 0xff;
}

void GAME_IRAM docastle::ioWrite(unsigned short Addr, unsigned char Value) {
  if (current_cpu == SLAVE_CPU) {
    if ((Addr & LATCH_PAGE) == bus.slaveLatch) {
      latch = Value;  // sub_to_main_w
      latch_fresh = true;
      main_wait = false;
      return;
    }
    if ((Addr & SOUND_PAGE) == bus.slaveSound) {
      sn[(Addr >> 10) & 3].write(Value);
      sn_wait = SN_WAIT_CYCLES;
    }
    return;  // c000-c087 writes: flipscreen, upright cabinet only
  }

  const uint16_t sprites = bus.mainSprites;
  if (Addr >= sprites && Addr < sprites + SPRITE_BYTES_MAP) {
    memory[DOCASTLE_MEM_SPRITES + (Addr - sprites)] = Value;
    return;
  }
  if ((Addr & LATCH_PAGE) == LATCH) {
    latch = Value;  // main_to_sub_w: WAIT until the slave reads it
    latch_fresh = false;
    main_wait = true;
    return;
  }
  if (Addr == bus.mainNmi) {
    slave_nmi = true;  // dorunrun a800 (watchdog) and other writes: ignored
  }
}

// TMS1025 port data for a select value, both 4 bit halves at once
uint8_t docastle::inputPort(uint8_t select) {
  const unsigned int keys = input->buttons_get();
  uint8_t v = 0xff;
  switch (select) {
  case SEL_DSW2:
    return variant.dsw2;
  case SEL_DSW1:
    return variant.dsw1;
  case SEL_JOYS:
    if (keys & BUTTON_RIGHT) {
      v &= ~JOY_RIGHT;
    }
    if (keys & BUTTON_UP) {
      v &= ~JOY_UP;
    }
    if (keys & BUTTON_LEFT) {
      v &= ~JOY_LEFT;
    }
    if (keys & BUTTON_DOWN) {
      v &= ~JOY_DOWN;
    }
    return v;
  case SEL_BUTTONS:
    if (keys & BUTTON_FIRE) {
      v &= ~BTN_FIRE;
    }
    if (keys & BUTTON_START) {
      v &= variant.startButton2 ? ~(BTN_START1 | BTN_BUTTON2) : ~BTN_START1;
    }
    return v;
  case SEL_SYSTEM:
    if (coin_frames) {
      v &= ~SYS_COIN1;
    }
    return v;
  default:
    return 0;  // unconnected ports 4 and 6
  }
}

// inputs_flipscreen_r: data of the port the previous read selected, then
// latch this address as the new select (select 0 keeps the data)
uint8_t docastle::readInputs(uint8_t offset) {
  if (mux_select != 0) {
    mux_data = inputPort(mux_select);
  }
  mux_select = offset & 7;
  return mux_data;
}

// main_from_sub_r: a read asserts WAIT, the slave's next latch access ends
// it and the read is retried. Both CPUs LDIR through the latch (main 0x00df
// reads, slave 0x007d writes), a byte every 21 cycles. This lockstep orders
// whole instructions, not bus cycles, so a read waits for a byte the slave
// wrote since main's last access: no byte is read twice or skipped. The
// game reads the latch only by LDIR, the one opcode checked before a step.
bool GAME_IRAM docastle::latchReadBlocks() {
  const Z80 &z = cpu[MAIN_CPU];
  if (mainFetchByte(z.PC.W) != OP_ED) {
    return false;
  }
  const uint8_t op = mainFetchByte(z.PC.W + 1);
  if ((op != OP_LDIR && op != OP_LDI) || (z.HL.W & LATCH_PAGE) != LATCH) {
    return false;
  }
  main_wait = !latch_fresh;
  return main_wait;
}

// Idle loops only wait for an IRQ, which arrives at a line start: no need
// to step them. The pass after the IRQ runs normally.
bool GAME_IRAM docastle::mainIdle() {
  const Z80 &z = cpu[MAIN_CPU];
  if (main_irq || !z80IrqReady(z)) {
    return false;
  }
  if (variant.mainIdlePc && z.PC.W == variant.mainIdlePc) {
    return true;
  }
  return z.PC.W == variant.mainPollPc &&
         (memory[DOCASTLE_MEM_MAIN_RAM + variant.mainPollRam] & variant.mainPollBit);
}

bool GAME_IRAM docastle::slaveIdle() {
  const Z80 &z = cpu[SLAVE_CPU];
  if (slave_nmi || slave_irq || !z80IrqReady(z) || !variant.slaveIdlePc ||
      z.PC.W != variant.slaveIdlePc) {
    return false;
  }
  return memory[DOCASTLE_MEM_SLAVE_RAM + variant.slaveIrqCountRam] < SLAVE_IRQS_FRAME;
}

int GAME_IRAM docastle::stepMain() {
  Z80 &z = cpu[MAIN_CPU];
  selectCpu(MAIN_CPU, maps[MAIN_CPU]);
  if (main_irq && z80IrqReady(z)) {
    IntZ80(&z, INT_RST38);
    main_irq = false;
    game_started = 1;
  }
  if (latchReadBlocks()) {
    return 0;
  }
  return z80StepCycles(z);
}

int GAME_IRAM docastle::stepSlave() {
  Z80 &z = cpu[SLAVE_CPU];
  selectCpu(SLAVE_CPU, maps[SLAVE_CPU]);
  if (slave_nmi) {
    IntZ80(&z, INT_NMI);
    slave_nmi = false;
  }
  if (slave_irq && z80IrqReady(z)) {
    IntZ80(&z, INT_RST38);  // HOLD_LINE: until accepted
    slave_irq = false;
  }
  sn_wait = 0;
  const int used = z80StepCycles(z);
  return used + sn_wait;
}

void HAL_HOT_CODE docastle::run_frame(void) {
  int main_t = main_carry, slave_t = slave_carry;  // cycles into the frame

  const bool coin = input->buttons_get() & BUTTON_COIN;
  if (coin && !coin_last) {
    coin_frames = COIN_PULSE_FRAMES;
  } else if (coin_frames) {
    coin_frames--;
  }
  coin_last = coin;

  for (int line = 0; line < LINES; line++) {
    if (line == VBLANK_LINE) {
      vblank.publish([this](VideoState &v) {
        memcpy(v.video, memory + DOCASTLE_MEM_VIDEO, TILE_BYTES);
        memcpy(v.color, memory + DOCASTLE_MEM_COLOR, TILE_BYTES);
        memcpy(v.sprites, memory + DOCASTLE_MEM_SPRITES, SPRITE_BYTES);
      });
    }
    if (line == VSYNC_LINE) {
      main_irq = true;  // held until accepted
    }
    if (line % SLAVE_IRQ_PERIOD == SLAVE_IRQ_FIRST) {
      slave_irq = true;
    }

    // lockstep: the CPU behind runs; main in WAIT stalls behind the slave.
    // Idle main sleeps to the line end; idle slave keeps pace with main,
    // which may send it an NMI.
    const int end = (line + 1) * LINE_CYCLES;
    while (main_t < end || slave_t < end) {
      if (main_t <= slave_t ? main_t < end : slave_t >= end) {
        if (main_wait) {
          main_t = slave_t < end ? slave_t + 1 : end;
          continue;
        }
        if (mainIdle()) {
          main_t = end;
          continue;
        }
        main_t += stepMain();
      } else {
        if (slaveIdle()) {
          slave_t = main_t < end ? main_t : end;
          continue;
        }
        slave_t += stepSlave();
      }
    }
  }
  main_carry = main_t - LINES * LINE_CYCLES;  // last opcode overshoot
  slave_carry = slave_t - LINES * LINE_CYCLES;
  selectCpu(MAIN_CPU, maps[MAIN_CPU]);
}

// ── video core ──

// MAME draws offs 0x1fc first, 0 last; the first drawn wins: keep that order
void docastle::prepare_frame(void) {
  vblank.read(video);

  active_sprites = 0;
  for (int offs = SPRITE_BYTES - 4; offs >= 0; offs -= 4) {
    const uint8_t *sr = video.sprites + offs;
    const int sy = sr[0] - SPRITE_Y_OFS;
    if (sy <= -16 || sy >= SCREEN_H) {
      continue;
    }
    sprite_S &s = sprite[active_sprites++];
    s.x = ((sr[1] + 8) & 0xff) - 8;
    s.y = sy;
    s.code = sr[3];
    s.color = sr[2] & SPRITE_COLOR;
    s.flip_x = (sr[2] & SPRITE_FLIPX) != 0;
    s.flip_y = (sr[2] & SPRITE_FLIPY) != 0;
  }
}

// Strip k covers native x 8 * (33 - k) + 7 - r for row r: one tile column.
// romconv stores tiles rotated, so gfx row r is that x, nibble c is y & 7.
void docastle::renderTiles(int strip) {
  const int tc = 33 - strip;
  const bool high = fg_high;  // a member load per pixel otherwise (fg stores may alias)

  for (int tr = TILE_ROW0; tr < TILE_ROW0 + SCREEN_H / 8; tr++) {
    const int t = tr * TILE_COLS + tc;
    const uint8_t color = video.color[t];
    const uint32_t *gfx = tiles[video.video[t] + ((color & TILE_CODE_HI) ? 256 : 0)];
    const uint16_t *pal = palette + (color & TILE_COLOR) * 8;
    const int y0 = (tr - TILE_ROW0) * 8;

    for (int r = 0; r < 8; r++) {
      const uint32_t bits = gfx[r];
      uint16_t *dst = frame_buffer + r * OUT_WIDTH + COL_OFFSET + y0;
      uint8_t *fgp = fg[r] + y0;
      for (int c = 0; c < 8; c++) {
        const uint8_t pen = (bits >> (4 * c)) & 15;
        dst[c] = pal[pen & 7];
        fgp[c] = (pen >= PEN_FG) == high;
      }
    }
  }
}

// MAME draw_sprites with the priority bitmap (prio_transmask adds bit 31 to
// pmask): an opaque pen (8-15) takes a free pixel, a taken pixel stays with
// the earlier sprite. Pen 15 only takes the pixel (mask), never draws. Tile
// pens 8-15 are drawn over all sprites, so those pixels are skipped here.
void docastle::renderSprites(int strip) {
  memset(covered, 0, sizeof(covered));
  const int x_last = 8 * (33 - strip) + 7;  // native x of strip row 0

  for (int i = 0; i < active_sprites; i++) {
    const sprite_S &s = sprite[i];
    if (x_last - 7 > s.x + 15 || x_last < s.x) {
      continue;
    }
    const uint32_t (*gfx)[2] = sprite_gfx[s.code];
    const uint16_t *pal = palette + s.color * 8;

    for (int r = 0; r < 8; r++) {
      const int xi = x_last - r - s.x;
      if (xi < 0 || xi > 15) {
        continue;
      }
      const uint32_t *bits = gfx[s.flip_x ? xi : 15 - xi];
      if (!(bits[0] | bits[1])) {
        continue;
      }
      uint16_t *dst = frame_buffer + r * OUT_WIDTH + COL_OFFSET;
      for (int yi = 0; yi < 16; yi++) {
        const int y = s.y + yi;
        if (y < 0 || y >= SCREEN_H) {
          continue;
        }
        const int n = s.flip_y ? 15 - yi : yi;
        const uint8_t pen = (bits[n >> 3] >> (4 * (n & 7))) & 15;
        if (pen < PEN_FG) {
          continue;
        }
        if (covered[r][y]) {
          continue;
        }
        covered[r][y] = 1;
        if (pen != PEN_MASK && !fg[r][y]) {
          dst[y] = pal[pen & 7];
        }
      }
    }
  }
}

// ROT0: strip k covers native y 8 * (k - 6) + r, one tile row; panel
// column x - 8 shows native x 8..247 (tile columns 1..30).
void docastle::renderTiles0(int strip) {
  const int tr = TILE_ROW0 + strip - ROT0_FIRST_STRIP;
  const bool high = fg_high;  // a member load per pixel otherwise (fg stores may alias)

  for (int tc = 1; tc <= ROT0_WIDTH / 8; tc++) {
    const int t = tr * TILE_COLS + tc;
    const uint8_t color = video.color[t];
    const uint32_t *gfx = tiles[video.video[t] + ((color & TILE_CODE_HI) ? 256 : 0)];
    const uint16_t *pal = palette + (color & TILE_COLOR) * 8;
    const int x0 = tc * 8 - ROT0_X0;

    for (int r = 0; r < 8; r++) {
      const uint32_t bits = gfx[r];
      uint16_t *dst = frame_buffer + r * ROT0_WIDTH + x0;
      uint8_t *fgp = fg[r] + x0;
      for (int c = 0; c < 8; c++) {
        const uint8_t pen = (bits >> (4 * c)) & 15;
        dst[c] = pal[pen & 7];
        fgp[c] = (pen >= PEN_FG) == high;
      }
    }
  }
}

// renderSprites with native rows: gfx row = sprite line, word 0 x 0-7,
// word 1 x 8-15
void docastle::renderSprites0(int strip) {
  memset(covered, 0, sizeof(covered));
  const int y_first = 8 * (strip - ROT0_FIRST_STRIP);  // native y of strip row 0

  for (int i = 0; i < active_sprites; i++) {
    const sprite_S &s = sprite[i];
    if (y_first > s.y + 15 || y_first + 7 < s.y) {
      continue;
    }
    const uint32_t (*gfx)[2] = sprite_gfx[s.code];
    const uint16_t *pal = palette + s.color * 8;

    for (int r = 0; r < 8; r++) {
      const int yi = y_first + r - s.y;
      if (yi < 0 || yi > 15) {
        continue;
      }
      const uint32_t *bits = gfx[s.flip_y ? 15 - yi : yi];
      if (!(bits[0] | bits[1])) {
        continue;
      }
      uint16_t *dst = frame_buffer + r * ROT0_WIDTH;
      for (int xi = 0; xi < 16; xi++) {
        const int x = s.x + xi - ROT0_X0;
        if (x < 0 || x >= ROT0_WIDTH) {
          continue;
        }
        const int n = s.flip_x ? 15 - xi : xi;
        const uint8_t pen = (bits[n >> 3] >> (4 * (n & 7))) & 15;
        if (pen < PEN_FG) {
          continue;
        }
        if (covered[r][x]) {
          continue;
        }
        covered[r][x] = 1;
        if (pen != PEN_MASK && !fg[r][x]) {
          dst[x] = pal[pen & 7];
        }
      }
    }
  }
}

void docastle::render_row(short row) {
  if (variant.orientation == ROT0) {
    if (row < ROT0_FIRST_STRIP || row > ROT0_LAST_STRIP) {
      memset(frame_buffer, 0, ROT0_WIDTH * 8 * sizeof(uint16_t));
      return;
    }
    renderTiles0(row);
    renderSprites0(row);
    return;
  }

  if (row < FIRST_STRIP || row > LAST_STRIP) {
    memset(frame_buffer, 0, OUT_WIDTH * 8 * sizeof(uint16_t));
    return;
  }
  // columns outside the 192 native lines stay black
  for (int r = 0; r < 8; r++) {
    memset(frame_buffer + r * OUT_WIDTH, 0, COL_OFFSET * sizeof(uint16_t));
    memset(frame_buffer + r * OUT_WIDTH + COL_OFFSET + SCREEN_H, 0,
           (OUT_WIDTH - COL_OFFSET - SCREEN_H) * sizeof(uint16_t));
  }
  renderTiles(row);
  renderSprites(row);
}

// ── audio, video core ──

// 4 x SN76489A at 0.25 each in MAME: sum and clip. A tone at full volume
// is +-90 here; the game rarely plays more than 4 at once.
void docastle::renderAudio(int16_t *out, int n) {
  Sn76489::renderBank(sn, out, n);
  audioClampAll(out, n, AUDIO_MAX);
}

bool docastle::creditWaiting() const {
  return memory[DOCASTLE_MEM_MAIN_RAM + variant.gameStateRam] == STATE_CREDIT;
}

#ifdef LED_PIN
// logo colors (quantized logos/docastle.png): red, blue, yellow, pale yellow
static constexpr CRGB DOCASTLE_LED_RED(0xd90008), DOCASTLE_LED_BLUE(0x0000fb);
static constexpr CRGB DOCASTLE_LED_YELLOW(0xffd67d), DOCASTLE_LED_PALE(0xffff8a);

static const uint8_t BLINK_FRAMES = 16;

const CRGB docastle::MENU_LEDS[NUM_LEDS] = {
    DOCASTLE_LED_RED, DOCASTLE_LED_BLUE, DOCASTLE_LED_YELLOW, DOCASTLE_LED_PALE,
    DOCASTLE_LED_YELLOW, DOCASTLE_LED_BLUE, DOCASTLE_LED_RED};

// blinks yellow while a credit waits for START
void docastle::gameLeds(CRGB *leds) {
  creditBlink(leds, MENU_LEDS, DOCASTLE_LED_YELLOW);
}

// menu colors, all LEDs blink in color while a credit waits for START
void docastle::creditBlink(CRGB *leds, const CRGB *menu, const CRGB &color) {
  blink++;
  if (creditWaiting() && (blink & BLINK_FRAMES)) {
    fill_solid(leds, NUM_LEDS, color);
    return;
  }
  ledShow(leds, menu);
}
#endif

#endif
