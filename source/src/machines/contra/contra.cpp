#include "../../catalog.h"
#ifdef GAME_CONTRA

#include "contra.h"
#include "contra_rom_main.h"
#include "contra_prom.h"
#include "contra_gfx.h"
#include "contra_tile_index.h"
#include "contra_sid.h"

// one frame = 264 lines of 384 px at 6 MHz, CPU 3 MHz: 50688 cycles
static constexpr int LINES = 264;
static constexpr int CYCLES_LINE = 192;
static constexpr int VBLANK_LINE = 240;   // K007121 IRQ and sprite latch

static constexpr uint16_t REGS_END = 0x0100;
static constexpr uint16_t MAP_RAM = 0x0400;    // first RAM page without registers
static constexpr uint16_t BANK_BASE = 0x6000, FIXED_BASE = 0x8000;
static constexpr uint32_t BANK_SIZE = 0x2000;
static constexpr uint32_t FIXED_ROM = 0x8000;    // 8000-ffff = upper half of contra_rom_hi
static constexpr uint8_t BANK_MASK = 0x0f;
static constexpr uint16_t BANK_SELECT = 0x7000;

// main loop task poll, left once the IRQ handler clears bit 7 of the flag:
//   8126 LDX <$0E / LDD ,X / ASLA / BCC $8108 / BRA $8126
static constexpr uint16_t IDLE_PC = 0x8126;
static constexpr uint8_t IDLE_PTR = 0x0e;      // direct page pointer to the flag
static constexpr uint8_t IDLE_BUSY = 0x80;

static constexpr uint16_t SND_LATCH = 0x1c;
static constexpr uint16_t SID_FX_ENTRY = 0x04f1;   // Gryzor.sid: effect A = 0-8
static constexpr uint8_t SID_FX_SONG = 3;          // songs 3-11 = effects 0-8

static constexpr uint8_t CTRL_IRQ = 7;           // b1 IRQ enable, 0 acknowledges
static constexpr uint8_t CTRL7_IRQ_ENABLE = 0x02;
static constexpr uint8_t CTRL3_SPRITE_BANK = 0x08;   // sprite list at +0x800

// video, see contra.h
static constexpr int WIDTH = 224;
static constexpr int TOP = 4;                 // panel line of native X 0
static constexpr int NATIVE_W = 280;
static constexpr int HUD_END = 40;            // native X 0..39: text layer
static constexpr int VIS_LAST_Y = 239;
static constexpr int SCROLL_X_BIAS = 40;      // MAME set_scrollx(ctrl0 - 40)
static constexpr int CODES = 16384;           // tile codes per K007121
static constexpr uint8_t LAYER_CHIP[3] = {0, 1, 0};
static constexpr uint16_t LAYER_CRAM[3] = {CONTRA_CRAM0, CONTRA_CRAM1, CONTRA_CRAM2};
static constexpr uint16_t LAYER_VRAM[3] = {CONTRA_VRAM0, CONTRA_VRAM1, CONTRA_VRAM2};
static constexpr int SPRITE_DX = 40;          // MAME set_sprite_offsets(40, 16)
// flags: chip, then the SpriteFlip bits (flip x = native columns = cell
// rows, flip y = pixels of a cell row)
static constexpr uint8_t BLOCK_CHIP1 = 0x01, BLOCK_FLIP_SHIFT = 1;
static constexpr uint8_t BLOCK_FLIPX = FLIP_ROWS << BLOCK_FLIP_SHIFT, BLOCK_FLIPY = FLIP_PIXELS << BLOCK_FLIP_SHIFT;
static constexpr int CONTRA_STRIP_W = WIDTH;

// main CPU inputs (konamipt.h KONAMI8_SYSTEM_UNK / KONAMI8_B12_UNK), active low
static constexpr uint8_t SYS_COIN1 = 0x01, SYS_START1 = 0x08;
static constexpr uint8_t P1_LEFT = 0x01, P1_RIGHT = 0x02, P1_UP = 0x04, P1_DOWN = 0x08;
static constexpr uint8_t P1_FIRE = 0x10, P1_JUMP = 0x20;

// jump on the START button: BUTTON_START with a COIN pin (EXTRA is then
// COIN) or the galagino controller, else START itself reports as
// BUTTON_EXTRA (BUTTON_START only follows a virtual coin), as gng
#ifdef INPUT_START_BUTTON
static const unsigned int JUMP_KEY = BUTTON_START;
#else
static const unsigned int JUMP_KEY = BUTTON_EXTRA;
#endif

contra::contra()
  : contra_rom_lo(contra_rom_lo_blob), contra_rom_hi(contra_rom_hi_blob), contra_lut(contra_lut_blob),
    contra_tiles(contra_tiles_blob), contra_tile_index(contra_tile_index_blob), contra_sid(contra_sid_blob) {
  // m6809_reset() reads the reset vector through fixed
  const uint8_t *lo = contra_rom_lo.data(), *hi = contra_rom_hi.data();
  for (uint32_t b = 0; b < BANKS; b++) {
    banks[b] = (b < BANKS / 2 ? lo : hi) + (b % (BANKS / 2)) * BANK_SIZE;
  }
  fixed = hi + FIXED_ROM;
  lut = contra_lut.data();
  tiles = contra_tiles.data();
  tile_index = contra_tile_index.data();

  ram = Arena::alloc<uint8_t>(CONTRA_RAM_END);
  vblank = Arena::create<Seqlock<VideoState>>();
  video = Arena::create<VideoState>();
  sprite_latch = (uint8_t(*)[SPRITE_LIST])Arena::alloc<uint8_t>(CHIPS * SPRITE_LIST);
  tune_ok = psidParse(contra_sid.data(), contra_sid.size(), &tune) &&
            player.load(tune, Arena::alloc<uint8_t>(TUNE_RAM_SIZE), TUNE_RAM_SIZE);
  if (!tune_ok) {
    printf("contra: Gryzor.sid is not a supported PSID\n");
  }

  pens = (uint16_t(*)[COLORS][PENS])Arena::alloc<uint16_t>(CHIPS * COLORS * PENS);
  blocks = Arena::alloc<SpriteBlock>(CHIPS * (MAX_BLOCKS + BLOCKS_LIMIT));
  main_map = Arena::create<MemMap>();
}

void contra::reset() {
  machineBase::reset();
  memset(ram, 0, CONTRA_RAM_END);
  memset(ctrl, 0, sizeof(ctrl));
  memset(math_regs, 0, sizeof(math_regs));
  product = quotient = remainder = 0;
  bank = 0;
  irq_line = false;
  memset(sprite_latch, 0, CHIPS * SPRITE_LIST);
  snd_wr = snd_rd = 0;
  sid_on = music_on = false;
  pens_valid = false;

  // RAM after the register page, the ROM bank (reads: 7000 is the bank
  // select) and the fixed ROM
  main_map->mapRead(MAP_RAM, CONTRA_RAM_END - 1, ram + MAP_RAM);
  main_map->mapWrite(MAP_RAM, CONTRA_RAM_END - 1, ram + MAP_RAM);
  map_bank();
  main_map->mapRead(FIXED_BASE, 0xffff, fixed);
  m6809_reset_map(&main_cpu, main_map->pages());
}

void contra::map_bank() {
  main_map->mapRead(BANK_BASE, FIXED_BASE - 1, banks[bank]);
}

// ---- Main CPU ----

// opcodes are data: pages without a fetch entry (none in play)
unsigned char contra::m6809_read_opcode(m6809_state *s, uint16_t addr) {
  return m6809_peek(s, addr);
}

// register page: the rest is in the map
unsigned char contra::m6809_read(m6809_state *s, uint16_t addr) {
  if (addr < REGS_END) {
    return readPort(addr);
  }
  return ram[addr];
}

// buttons_get() only for the input ports: it has side effects (virtual
// coin, reset timer)
uint8_t contra::readPort(uint16_t addr) {
  switch (addr) {
    case 0x10:
      return readSystem(input->buttons_get());
    case 0x11:
      return readPlayer1(input->buttons_get());
    case 0x12:
      return 0xff;   // player 2
    case 0x14:
      return CONTRA_DSW1;
    case 0x15:
      return CONTRA_DSW2 | (input->demoSoundsOff() ? CONTRA_DSW2_DEMO_SOUND_OFF : 0);
    case 0x16:
      return CONTRA_DSW3;
  }
  if (addr >= 0x08 && addr < 0x10) {
    return readMath(addr - 0x08);
  }
  return ram[addr];   // K007121 scroll RAM 20-5f, 80-bf
}

uint8_t contra::readSystem(unsigned int keys) {
  uint8_t v = 0xff;
  if (keys & BUTTON_COIN) {
    v &= ~SYS_COIN1;
  }
  if (keys & BUTTON_START) {
    v &= ~SYS_START1;
  }
  return v;
}

uint8_t contra::readPlayer1(unsigned int keys) {
  uint8_t v = 0xff;
  if (keys & BUTTON_LEFT) {
    v &= ~P1_LEFT;
  }
  if (keys & BUTTON_RIGHT) {
    v &= ~P1_RIGHT;
  }
  if (keys & BUTTON_UP) {
    v &= ~P1_UP;
  }
  if (keys & BUTTON_DOWN) {
    v &= ~P1_DOWN;
  }
  if (keys & (BUTTON_FIRE | BUTTON_A | BUTTON_L1)) {
    v &= ~P1_FIRE;
  }
  if (keys & (JUMP_KEY | BUTTON_B | BUTTON_R1)) {
    v &= ~P1_JUMP;
  }
  return v;
}

void contra::m6809_write(m6809_state *s, uint16_t addr, uint8_t val) {
  if (addr == BANK_SELECT) {
    bank = val & BANK_MASK;
    map_bank();
    return;
  }
  if (addr >= CONTRA_RAM_END) {
    return;
  }
  ram[addr] = val;
  if (addr >= REGS_END) {
    return;
  }

  if (addr < 0x08) {
    writeCtrl(0, addr, val);
  } else if (addr < 0x10) {
    writeMath(addr - 0x08, val);
  } else if (addr >= 0x60 && addr < 0x68) {
    writeCtrl(1, addr - 0x60, val);
  } else if (addr == SND_LATCH) {
    game_started = 1;   // first sound command: attract runs
    const uint8_t next = (snd_wr + 1) & (SND_RING - 1);
    if (next != snd_rd) {   // full: drop
      snd_ring[snd_wr] = val;
      snd_wr = next;
    }
  }
  // 18 coin counter, 1a sound IRQ, 1e watchdog: ignored
}

void contra::writeCtrl(int chip, uint8_t reg, uint8_t val) {
  // k007121.cpp ctrl_w: clearing the enable bit acknowledges the IRQ
  if (chip == 0 && reg == CTRL_IRQ && !(val & CTRL7_IRQ_ENABLE)) {
    irq_line = false;
    main_cpu.irq_pending = 0;
  }
  ctrl[chip][reg] = val;
}

// ---- 007452 math chip (k007452.cpp) ----

void contra::writeMath(uint8_t reg, uint8_t val) {
  if (reg >= MATH_REGS) {
    return;
  }
  math_regs[reg] = val;

  if (reg == 1) {
    product = (uint16_t)(math_regs[0] * math_regs[1]);
    return;
  }
  if (reg != 5) {
    return;
  }
  const uint16_t dividend = (uint16_t)(math_regs[4] << 8 | math_regs[5]);
  const uint16_t divisor = (uint16_t)(math_regs[2] << 8 | math_regs[3]);
  quotient = divisor ? dividend / divisor : 0xffff;
  remainder = divisor ? dividend % divisor : 0;
}

uint8_t contra::readMath(uint8_t reg) {
  switch (reg) {
    case 0: return product & 0xff;
    case 1: return product >> 8;
    case 2: return remainder & 0xff;
    case 3: return remainder >> 8;
    case 4: return quotient & 0xff;
    case 5: return quotient >> 8;
  }
  return 0;
}

// ---- Frame ----

// at IDLE_PC with the flag still busy: the loop would only spin
bool contra::idle(void) {
  if (main_cpu.PC != IDLE_PC) {
    return false;
  }
  const uint16_t ptr = (uint16_t)(main_cpu.DP << 8 | IDLE_PTR);
  const uint16_t flag = (uint16_t)(m6809_peek(&main_cpu, ptr) << 8 | m6809_peek(&main_cpu, ptr + 1));
  return m6809_peek(&main_cpu, flag) & IDLE_BUSY;
}

// 264 lines; the IRQ is a level (k007121.cpp scanline()): asserted at line
// 240 while enabled, re-offered each line until the game clears it
void contra::run_frame(void) {
  int debt = 0;
  for (int line = 0; line < LINES; line++) {
    if (line == VBLANK_LINE) {
      publishVideo();
      irq_line |= (ctrl[0][CTRL_IRQ] & CTRL7_IRQ_ENABLE) != 0;
    }
    if (irq_line) {
      m6809_irq(&main_cpu);
    }

    debt += CYCLES_LINE;
    while (debt > 0) {
      if (idle()) {
        debt = 0;   // nothing but the IRQ ends the poll, no cycle timers to feed
        break;
      }
      const int c = m6809_step(&main_cpu, 4);
      debt -= c > 0 ? c : 1;
    }
  }
}

// Latch what render reads at line 240. The K007121 draws sprites into a
// framebuffer: the list latched here shows one frame later (MAME: the
// sprite list buffered at the vblank before the drawn frame).
void contra::publishVideo(void) {
  vblank->publish([this](VideoState &v) {
    memcpy(v.palette, &ram[CONTRA_PALETTE], sizeof(v.palette));
    for (int l = 0; l < LAYERS; l++) {
      memcpy(v.cram[l], &ram[LAYER_CRAM[l]], MAP_BYTES);
      memcpy(v.vram[l], &ram[LAYER_VRAM[l]], MAP_BYTES);
    }
    memcpy(v.sprites, sprite_latch, sizeof(v.sprites));
    memcpy(v.ctrl, ctrl, sizeof(v.ctrl));
  });
  latchSprites();
}

// k007121.cpp sprites_buffer(): the list bank selected by ctrl3 b3
void contra::latchSprites(void) {
  for (int c = 0; c < CHIPS; c++) {
    const uint16_t base = c ? CONTRA_SPRITES1 : CONTRA_SPRITES0;
    const uint16_t bank = (ctrl[c][3] & CTRL3_SPRITE_BANK) ? SPRITE_LIST : 0;
    memcpy(sprite_latch[c], &ram[base + bank], SPRITE_LIST);
  }
}

// ---- Video ----

void contra::prepare_frame(void) {
  vblank->read(*video);
  // pens depend on palette RAM only (the lookup PROMs are constant)
  if (!pens_valid || memcmp(pens_palette, video->palette, sizeof(pens_palette))) {
    buildPens();
    memcpy(pens_palette, video->palette, sizeof(pens_palette));
    pens_valid = true;
  }
  for (TileColumn &t : columns) {
    t.map_x = -1;
  }
  block_count = 0;
  listSprites(0);
  listSprites(1);
}

// MAME contra palette(): pen = chip << 11 | color << 4 | pix -> lookup PROM
// (chip << 1 | odd palette) -> palette RAM entry; pen 0 of even palettes
// with lookup 0 stays entry 0. xBGR555 -> RGB565, byte swapped.
void contra::buildPens(void) {
  for (int chip = 0; chip < CHIPS; chip++) {
    for (int color = 0; color < COLORS; color++) {
      const int pal = color >> 4;
      const uint8_t *prom = &lut[((chip << 1) | (pal & 1)) << 8 | (color & 15) << 4];
      opaque[chip][color] = 0;
      for (int pix = 0; pix < PENS; pix++) {
        const uint8_t entry = (!(pal & 1) && !prom[pix]) ? 0 : (uint8_t)(pal << 4 | prom[pix]);
        opaque[chip][color] |= entry ? 1u << pix : 0;
        const uint16_t w = video->palette[2 * entry] | video->palette[2 * entry + 1] << 8;
        const uint16_t r = w & 0x1f, g = (w >> 5) & 0x1f, b = (w >> 10) & 0x1f;
        const uint16_t v = (uint16_t)(r << 11 | (g << 1 | g >> 4) << 5 | b);
        pens[chip][color][pix] = (uint16_t)(v << 8 | v >> 8);
      }
    }
  }
}

// MAME get_tile_info / get_tx_tile_info: code bank bits from the attribute,
// selected by ctrl5 (and masked by ctrl4 on the scrolling layers)
uint16_t HAL_HOT_CODE contra::tileCode(int layer, int index, uint8_t &color) const {
  const uint8_t *c = video->ctrl[LAYER_CHIP[layer]];
  const uint8_t attr = video->cram[layer][index];
  int bank = ((attr >> ((c[5] & 3) + 3)) & 1) | ((attr >> (((c[5] >> 2) & 3) + 2)) & 2) |
             ((attr >> (((c[5] >> 4) & 3) + 1)) & 4) | ((attr >> ((c[5] >> 6) & 3)) & 8);
  if (layer != 2) {
    const int mask = c[4] >> 4;
    bank = (bank & ~mask) | (c[4] & mask);
    bank = (attr >> 7) | bank << 1 | (c[3] & 1) << 5;
  } else {
    bank = (attr >> 7) | bank << 1;
  }
  color = (uint8_t)((c[6] & 0x30) * 2 + 16 + (attr & 7));
  return (uint16_t)(video->vram[layer][index] + bank * 256);
}

// The tiles and pens of map column map_x: 8 panel lines share them, so the
// bank decode and the flash tile_index reads run once per tile column
void HAL_HOT_CODE contra::loadColumn(int layer, int map_x) {
  TileColumn &t = columns[layer];
  const uint16_t chip_codes = LAYER_CHIP[layer] * CODES;
  for (int map_y = 0; map_y < MAP_TILES; map_y++) {
    uint8_t color;
    const uint16_t code = tileCode(layer, map_y * MAP_TILES + map_x, color);
    t.tile[map_y] = tiles[tile_index[chip_codes + code]];
    t.pen[map_y] = pens[LAYER_CHIP[layer]][color];
  }
  t.map_x = (int16_t)map_x;
}

// Strip lines of native X [xa, xb) (= panel lines) of a layer, one call
// per tile and run of lines in one map column (at most 2 runs per strip).
// A cell row is one native column of a tile, native Y descending: tile row
// map_y starts at panel column py0 - 8 * map_y - 7 (mod 256).
void HAL_HOT_CODE contra::drawLayer(const blit::Strip &s, int layer, int xa, int xb, uint16_t opaque) {
  const uint8_t *c = video->ctrl[LAYER_CHIP[layer]];
  const bool scrolls = layer != 2;
  const int dx = scrolls ? c[0] - SCROLL_X_BIAS : 0;
  const int py0 = (VIS_LAST_Y + (scrolls ? c[2] : 0)) & 0xff;
  TileColumn &t = columns[layer];

  for (int x = xa; x < xb;) {
    const int px = (x + dx) & 0xff;
    const int first = px & 7;
    const int n = 8 - first < xb - x ? 8 - first : xb - x;
    if (t.map_x != px >> 3) {
      loadColumn(layer, px >> 3);
    }
    const uint8_t line = (uint8_t)(x - s.top);
    int map_y = py0 >> 3;
    for (int col = (py0 & 7) - 7; col < CONTRA_STRIP_W; col += 8, map_y = (map_y - 1) & (MAP_TILES - 1)) {
      const blit::Cells<uint32_t> cells = {t.tile[map_y], 8, 8};
      blit::rows(s, cells, col, line, (uint8_t)first, (uint8_t)n, FLIP_NONE, t.pen[map_y], opaque);
    }
    x += n;
  }
}

// k007121.cpp sprites_draw(): the list ends where its 8x8 blocks reach 264;
// each sprite is 1-16 blocks, code bits from bytes 0, 1 and 4
void contra::listSprites(int chip) {
  static const uint8_t X_OFFSET[4] = {0x0, 0x1, 0x4, 0x5};
  static const uint8_t Y_OFFSET[4] = {0x0, 0x2, 0x8, 0xa};
  const uint8_t *src = video->sprites[chip];
  const uint8_t color_bank = (video->ctrl[chip][6] & 0x30) << 1;

  for (int used = 0, i = 0; used < MAX_BLOCKS; i++, src += SPRITE_BYTES) {
    const uint8_t attr = src[4];
    int w = 1, h = 1, align = 0;
    switch (attr & 0x0e) {
      case 0x02: w = 2; align = 1; break;
      case 0x04: h = 2; align = 2; break;
      case 0x00: w = h = 2; align = 3; break;
      case 0x08: w = h = 4; align = 0xf; break;
    }
    used += w * h;

    int number = (src[0] + ((src[1] & 3) << 8) + ((attr & 0xc0) << 4)) << 2;
    number = (number + ((src[1] >> 2) & 3)) & ~align;
    const int sx = src[3] - ((attr & 1) ? 256 : 0) + SPRITE_DX;
    const int sy = src[2] >= 240 ? src[2] - 256 : src[2];
    const bool flipx = attr & 0x10, flipy = attr & 0x20;
    const uint8_t color = (uint8_t)((src[1] >> 4) + color_bank);
    const uint8_t flags = (uint8_t)((chip ? BLOCK_CHIP1 : 0) | (flipx ? BLOCK_FLIPX : 0) | (flipy ? BLOCK_FLIPY : 0));

    for (int y = 0; y < h; y++) {
      for (int x = 0; x < w; x++) {
        const int code = number + X_OFFSET[flipx ? w - 1 - x : x] + Y_OFFSET[flipy ? h - 1 - y : y];
        const int bx = sx + x * 8, by = sy + y * 8;
        if (bx + 8 <= HUD_END || bx >= NATIVE_W || by + 8 <= 16 || by > VIS_LAST_Y) {
          continue;
        }
        SpriteBlock &b = blocks[block_count++];
        b.x = (int16_t)bx;
        b.col = (int16_t)(VIS_LAST_Y - by - 7);
        b.tile = tile_index[chip * CODES + code];
        b.color = color;
        b.flags = flags;
      }
    }
  }
}

// blocks over the strip's lines, clipped to X 40..279 and the 224 columns
void HAL_HOT_CODE contra::drawSprites(const blit::Strip &s) {
  const int x0 = s.top;
  const int lo = x0 > HUD_END ? x0 : HUD_END;
  const int hi = x0 + blit::LINES < NATIVE_W ? x0 + blit::LINES : NATIVE_W;
  for (int i = 0; i < block_count; i++) {
    const SpriteBlock &b = blocks[i];
    const int a = b.x > lo ? b.x : lo;
    const int e = b.x + 8 < hi ? b.x + 8 : hi;
    if (a >= e) {
      continue;
    }
    const int chip = b.flags & BLOCK_CHIP1;
    const blit::Cells<uint32_t> cells = {tiles[b.tile], 8, 8};
    blit::rows(s, cells, b.col, (uint8_t)(a - x0), (uint8_t)(a - b.x), (uint8_t)(e - a), b.flags >> BLOCK_FLIP_SHIFT,
               pens[chip][b.color], opaque[chip][b.color]);
  }
}

// MAME screen_update: background pen, layer 1, layer 0, sprites #0, #1
// (X 40..279); text layer over X 0..39
void HAL_HOT_CODE contra::render_row(short row) {
  const blit::Strip s(frame_buffer, CONTRA_STRIP_W, row * 8 - TOP);
  const int xa = s.top > 0 ? s.top : 0;
  const int xb = s.top + blit::LINES < NATIVE_W ? s.top + blit::LINES : NATIVE_W;
  const int hud = xb < HUD_END ? xb : HUD_END;

  if (xa < hud) {
    const uint16_t bg = pens[1][(video->ctrl[1][6] & 0x30) * 2 + 16][0];
    uint16_t *dst = frame_buffer + (xa - s.top) * CONTRA_STRIP_W;
    for (int i = 0; i < (hud - xa) * CONTRA_STRIP_W; i++) {
      dst[i] = bg;
    }
    drawLayer(s, 2, xa, hud, blit::SKIP_PEN0);
  }
  const int pa = xa > HUD_END ? xa : HUD_END;
  if (pa < xb) {
    drawLayer(s, 1, pa, xb, blit::ALL);   // opaque: covers the background pen
    drawLayer(s, 0, pa, xb, blit::SKIP_PEN0);
    drawSprites(s);
  }
}

// ---- Sound ----

// runs the tune's 6502 code, so on the audio core
void contra::cue(uint8_t cmd) {
  const ContraCue c = contraCue(cmd);
  switch (c.kind) {
    case CUE_STOP:
      sid_on = music_on = false;
      break;
    case CUE_MUSIC:
      player.start(c.arg);
      sid_on = music_on = true;
      break;
    case CUE_FX:
      if (music_on) {
        player.jsr(SID_FX_ENTRY, c.arg);
        break;
      }
      player.start(SID_FX_SONG + c.arg);
      sid_on = true;
      break;
    case CUE_NONE:
      break;
  }
}

void contra::renderAudio(int16_t *out, int n) {
  while (snd_rd != snd_wr) {
    const uint8_t cmd = snd_ring[snd_rd];
    snd_rd = (snd_rd + 1) & (SND_RING - 1);
    if (tune_ok) {
      cue(cmd);
    }
  }

  if (!sid_on) {
    memset(out, 0, n * sizeof(*out));
    return;
  }
  player.render(out, n);
  audioClampAll(out, n, AUDIO_MAX);
}

#ifdef LED_PIN
// logo colors: red, rust, beige
static constexpr CRGB CONTRA_LED_RED(0xa50000), CONTRA_LED_RUST(0x843110), CONTRA_LED_BEIGE(0xb8ac91);

const CRGB contra::MENU_LEDS[NUM_LEDS] = {
    CONTRA_LED_BEIGE, CONTRA_LED_RUST, CONTRA_LED_RED, CONTRA_LED_RED,
    CONTRA_LED_RED, CONTRA_LED_RUST, CONTRA_LED_BEIGE};

// red while FIRE is held
void contra::gameLeds(CRGB *leds) {
  ledSolidIf(leds, input->buttons_get() & BUTTON_FIRE, CONTRA_LED_RED, MENU_LEDS);
}
#endif

#endif // GAME_CONTRA
