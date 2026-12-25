#include "../../catalog.h"
#ifdef GAME_1943

#include "1943.h"
#include "../../emulation/z80_step.h"
#include "1943_rom.h"
#include "1943_sound.h"
#include "1943_chars.h"
#include "1943_bg1.h"
#include "1943_bg2.h"
#include "1943_sprites.h"
#include "1943_tilemap.h"
#include "1943_cmap.h"
#include "1943_dipswitches.h"

// action key: START with a COIN pin or the galagino controller, else EXTRA
// (without a COIN pin BUTTON_START only follows a virtual coin, 600 ms late)
#ifdef INPUT_START_BUTTON
static const unsigned int ACTION_KEY = BUTTON_START;
#else
static const unsigned int ACTION_KEY = BUTTON_EXTRA;
#endif

// main Z80 6 MHz: twice commando's 3 MHz budget per quarter frame
static const uint16_t MAIN_STEPS = 2 * INST_PER_FRAME;
static const uint16_t ROM_END = 0x8000;
static const uint16_t BANK_END = 0xc000;
static const uint16_t BANK_SIZE = 0x4000;

// sound Z80: 3 MHz, IRQ 4 x per frame (MAME 4 * 60 Hz). The IRQ handler
// returns to an "EI; JR $-1" idle loop at $007C; stepping it is wasted.
// Skipped at the EI: the JR runs in the EI shadow, no IRQ before it.
static const uint16_t SOUND_ROM_END = 0x8000;
static const uint16_t SOUND_IRQS = 4;
static const uint16_t SOUND_STEPS = 12500 / 4; // 3 MHz / 240 Hz, >= 4 cycles each
static const uint16_t SOUND_IDLE_PC = 0x007c;

// The main program's scheduler scans 16 task slots until one is due:
//   00b6: xor a / ld ($ef86),a / ld hl,$ef80 / ld de,8 / ld bc,$1000
//   00c3: di / ld a,($ef86) / or a / jr nz,$00b6 / ld a,(hl) / cp 4 /
//         jr nc,$00d6 / ei / add hl,de / inc c / djnz $00c3 / jr $00b6
// With no slot at 4 or more only the vblank IRQ changes that: 79 % of all
// instructions. Whole passes are skipped, so the IRQ lands on the same one.
static const uint16_t SCAN_PC = 0x00b6;
static const uint16_t TASKS = 0x0f80, TASK_BYTES = 8, TASK_COUNT = 16; // in work RAM
static const uint16_t TASKS_END = 0xe000 + TASKS + TASK_COUNT * TASK_BYTES;
static const uint8_t TASK_DUE = 4;
static const uint16_t SCAN_PASS = 5 + 11 * TASK_COUNT + 1; // instructions
static const uint32_t FM_RATE = 24000;         // audio.cpp I2S rate
// output of a full-scale FM chip beside +-75 of an SSG voice (0..16382 on the
// chip): MAME routes FM / SSG 0.10 / 0.15
static const int32_t FM_PEAK = 200;

static const uint8_t SND_PLAYER_DOWN = 0x05; // sound latch: player plane explodes

// $C804
static const uint8_t C804_BANK_SHIFT = 2;
static const uint8_t C804_BANK_MASK = 7;
static const uint8_t C804_SOUND_RESET = 0x20;
static const uint8_t C804_CHARS = 0x80;

// $D806 layer enables
static const uint8_t D806_BG1 = 0x10;
static const uint8_t D806_BG2 = 0x20;
static const uint8_t D806_SPRITES = 0x40;

// tilemaps: 2048 x 8 tiles of 32x32, SCAN_COLS, 2 bytes each; bg1 map at
// 0, bg2 at $8000. bg2 gfx has 128 tiles. attr b6 flip x, b7 flip y.
static const uint8_t TILE_ROWS = 8;
static const uint16_t BG2_MAP = 0x8000;
static const uint8_t BG2_CODE_MASK = 0x7f;
static const uint8_t ATTR_FLIPX = 0x40;
static const uint8_t ATTR_FLIPY = 0x80;

// native visible area -> tilemap: MAME scrolldx 128 / scrolldy 6 against
// the visible area x 128.., y 22..; sprites drawn at y + 6 the same way
static const int TILEMAP_Y_OFFSET = 16;

// sprite attribute: b7-5 code bits 10-8, b4 x bit 8 (subtracted), b3-0 color
static const uint8_t SPR_CODE_HI = 0xe0;
static const uint8_t SPR_SX_HI = 0x10;

_1943::_1943()
  : _1943_tilemap(_1943_tilemap_blob),
    _1943_bg2(_1943_bg2_blob),
    _1943_chars(_1943_chars_blob),
    _1943_cmap_chars(_1943_cmap_chars_blob),
    _1943_cmap_bg1(_1943_cmap_bg1_blob),
    _1943_cmap_bg2(_1943_cmap_bg2_blob),
    _1943_cmap_sprites(_1943_cmap_sprites_blob),
    _1943_pen_masks(_1943_pen_masks_blob),
    _1943_rom_fixed(_1943_rom_fixed_blob),
    _1943_rom_p03(_1943_rom_p03_blob),
    _1943_rom_p47(_1943_rom_p47_blob),
    _1943_sound(_1943_sound_blob),
    _1943_bg1(_1943_bg1_blob),
    _1943_sprites(_1943_sprites_blob) {
  tilemap = _1943_tilemap.data();
  bg2_tiles = _1943_bg2.data();
  chars = _1943_chars.data();
  cmap_chars = _1943_cmap_chars.data();
  cmap_bg1 = _1943_cmap_bg1.data();
  cmap_bg2 = _1943_cmap_bg2.data();
  cmap_sprites = _1943_cmap_sprites.data();
  bg1_clear = _1943_pen_masks.data()[0];
  spr_behind = _1943_pen_masks.data()[1];
  rom_fixed = _1943_rom_fixed.data();
  const uint8_t *p03 = _1943_rom_p03.data(), *p47 = _1943_rom_p47.data();
  for (uint8_t b = 0; b < ROM_PAGES; b++) {
    rom_page[b] = (b < ROM_PAGES / 2 ? p03 : p47) + (b % (ROM_PAGES / 2)) * BANK_SIZE;
  }
  sound_rom = _1943_sound.data();
  bg1_tiles = _1943_bg1.data();
  sprite_gfx = _1943_sprites.data();

  // skip fully transparent chars (most of the text layer)
  for (uint16_t c = 0; c < _1943_chars.size(); c++) {
    bool blank = true;
    for (int r = 0; r < 8; r++) {
      blank = blank && chars[c][r] == 0;
    }
    if (blank) {
      blank_chars[c >> 5] |= 1u << (c & 31);
    }
  }
}

void _1943::reset() {
  machineBase::reset();
  c804 = 0;
  d806 = 0;
  memset(scroll, 0, sizeof(scroll));
  sound_latch = 0;
  irq_pending = false;
  sound_reset = false;
  ym[0].reset();
  ym[1].reset();
  fm[0].reset();
  fm[1].reset();
  mapBank();
}

// Main CPU: ROM, the bank window 8000-bfff (remapped on the c804 write),
// fg RAM and work + sprite RAM through the map; scroll registers and I/O
// are left for ioRead / ioWrite. Sound CPU: ROM and RAM.
void _1943::start() {
  Z80Map &main = maps[0];
  main.mapRead(0x0000, ROM_END - 1, rom_fixed);
  mapBank();
  main.mapRead(0xd000, 0xd7ff, memory + FG_CODE);
  main.mapWrite(0xd000, 0xd7ff, memory + FG_CODE);
  main.mapRead(0xe000, 0xffff, memory + RAM);
  main.mapWrite(0xe000, 0xffff, memory + RAM);

  Z80Map &sound = maps[1];
  sound.mapRead(0x0000, SOUND_ROM_END - 1, sound_rom);
  sound.mapRead(0xc000, 0xc7ff, memory + SOUND_RAM);
  sound.mapWrite(0xc000, 0xc7ff, memory + SOUND_RAM);

  selectCpu(0, maps[0]);
}

void _1943::mapBank() {
  maps[0].mapRead(ROM_END, BANK_END - 1, rom_page[(c804 >> C804_BANK_SHIFT) & C804_BANK_MASK]);
}

unsigned char HAL_HOT_CODE _1943::ioRead(unsigned short Addr) {
  if (current_cpu) {
    return rdSound(Addr);
  }
  if (Addr >= 0xd800 && Addr <= 0xd804) {
    return scroll[Addr - 0xd800];
  }
  return rdInput(Addr);
}

unsigned char _1943::rdInput(unsigned short Addr) {
  const unsigned int keys = input->buttons_get();
  switch (Addr) {
    case 0xc000: { // SYSTEM: b6 COIN1, b0 START1, b3 VBLANK (unused, high)
      unsigned char v = 0xff;
      if (keys & BUTTON_COIN) { // level: the game debounces it
        v &= ~0x40;
      }
      if (keys & BUTTON_START) {
        v &= ~0x01;
      }
      return v;
    }
    case 0xc001: { // P1: b5 button 2, b4 fire, b3 U, b2 D, b1 L, b0 R
      unsigned char v = 0xff;
      if (keys & BUTTON_RIGHT) {
        v &= ~0x01;
      }
      if (keys & BUTTON_LEFT) {
        v &= ~0x02;
      }
      if (keys & BUTTON_DOWN) {
        v &= ~0x04;
      }
      if (keys & BUTTON_UP) {
        v &= ~0x08;
      }
      if (keys & (BUTTON_FIRE | BUTTON_L1)) {
        v &= ~0x10;
      }
      if (keys & (ACTION_KEY | BUTTON_B | BUTTON_R1)) {
        v &= ~0x20;
      }
      return v;
    }
    case 0xc003:
      return _1943_DIP_A;
    case 0xc004:
      return _1943_DIP_B;
    case 0xc007: // bootleg: protection patched out, expects 0
      return 0x00;
  }
  return 0xff;
}

void HAL_HOT_CODE _1943::ioWrite(unsigned short Addr, unsigned char Value) {
  if (current_cpu) {
    wrSound(Addr, Value);
    return;
  }
  if (Addr >= 0xd800 && Addr <= 0xd804) {
    scroll[Addr - 0xd800] = Value;
    return;
  }

  switch (Addr) {
    case 0xc800:
#ifdef LED_PIN
      if (Value == SND_PLAYER_DOWN) {
        led_flash = LED_FLASH_FRAMES;
      }
#endif
      sound_latch = Value;
      game_started = 1; // first command comes right after the boot test
      return;
    case 0xc804: { // also coin counters, flip (upright: unused)
      const bool hold = Value & C804_SOUND_RESET;
      if (hold && !sound_reset) {
        ResetZ80(&cpu[1]);
      }
      sound_reset = hold;
      c804 = Value;
      mapBank();
      return;
    }
    case 0xd806:
      d806 = Value;
      return;
  }
}

unsigned char HAL_HOT_CODE _1943::rdSound(unsigned short Addr) {
  if (Addr == 0xc800) {
    return sound_latch;
  }
  return 0x00; // $D800 MCU latch: no MCU on the bootleg
}

// $E000/$E001 YM2203 #1, $E002/$E003 #2: even = address, odd = data.
// Both YM2203 ports go to the chip (Ym2203: SSG registers 0-15, FM queue
// for the rest). The game sets prescaler 1/3: SSG 750 kHz (AY_INC).
void HAL_HOT_CODE _1943::wrSound(unsigned short Addr, unsigned char Value) {
  if (Addr < 0xe000 || Addr > 0xe003) {
    return;
  }

  const uint8_t chip = (Addr >> 1) & 1;
  if (!(Addr & 1)) {
    ym[chip].writeAddress(Value);
    return;
  }
  ym[chip].writeData(Value);
}

void HAL_HOT_CODE _1943::runSound() {
  if (sound_reset) {
    return;
  }
  selectCpu(1, maps[1]);
  Z80 *z = &cpu[1];
  IntZ80(z, INT_RST38);
  for (int i = 0; i < SOUND_STEPS; i++) {
    if (z->PC.W == SOUND_IDLE_PC && z80IrqReady(*z)) {
      break;
    }
    StepZ80(z);
  }
  selectCpu(0, maps[0]);
}

// Instructions of the whole scan passes that fit `left`, 0 when a task is
// due. Only after a complete pass: its registers are those of the next one.
uint16_t HAL_HOT_CODE _1943::skipScan(uint16_t left) const {
  const uint8_t *tasks = memory + RAM + TASKS;
  if (irq_pending || cpu[0].BC.B.h || cpu[0].HL.W != TASKS_END) {
    return 0;
  }
  for (uint8_t t = 0; t < TASK_COUNT; t++) {
    if (tasks[t * TASK_BYTES] >= TASK_DUE) {
      return 0;
    }
  }
  return left / SCAN_PASS * SCAN_PASS;
}

void HAL_HOT_CODE _1943::run_frame() {
  for (int q = 0; q < SOUND_IRQS; q++) {
    selectCpu(0, maps[0]);
    for (int i = 0; i < MAIN_STEPS; i++) {
      if (cpu[0].PC.W == SCAN_PC) {
        i += skipScan(MAIN_STEPS - i);
        if (i >= MAIN_STEPS) {
          break;
        }
      }
      // irq0_line_hold: the main loop runs with DI and only briefly EI
      if (irq_pending && z80IrqReady(cpu[0])) {
        IntZ80(&cpu[0], INT_RST38);
        irq_pending = false;
      }
      StepZ80(&cpu[0]);
    }
    runSound();
  }

  latchVideo();
  irq_pending = true;
}

// sprite RAM and scroll as the vblank IRQ sees them
void _1943::latchVideo() {
  vblank.publish([this](VideoState &v) {
    for (uint8_t s = 0; s < SPRITES; s++) {
      memcpy(v.sprites[s], memory + SPRITE_RAM + 32 * s, 4);
    }
    v.bg1_x = scroll[0] | (scroll[1] << 8);
    v.bg1_y = scroll[2];
    v.bg2_x = scroll[3] | (scroll[4] << 8);
    v.c804 = c804;
    v.d806 = d806;
  });
}

void HAL_HOT_CODE _1943::renderFm(int16_t *out, int n) {
  static const int CHUNK = 64; // Audio renders 64 samples per call
  for (int done = 0; done < n; done += CHUNK) {
    const int len = n - done < CHUNK ? n - done : CHUNK;
    int32_t acc[CHUNK] = {};
    fm[0].render(acc, len, FM_RATE);
    fm[1].render(acc, len, FM_RATE);
    for (int i = 0; i < len; i++) {
      out[done + i] = (int16_t)((acc[i] * FM_PEAK) >> 15);
    }
  }
}

// MAME draw order: entry 0 first, and the first sprite to cover a pixel
// keeps it, so the list stays in entry order
void _1943::prepare_frame() {
  vblank.read(video);

  spr_count = 0;
  if (!(video.d806 & D806_SPRITES)) {
    return;
  }
  for (uint8_t s = 0; s < SPRITES; s++) {
    const uint8_t *e = video.sprites[s];
    const int sx = e[3] - ((e[1] & SPR_SX_HI) << 4);
    const int vy = e[2] - TILEMAP_Y_OFFSET;
    if (sx <= -16 || vy <= -16 || vy >= WIDTH) {
      continue;
    }
    spr_list[spr_count++] = s;
  }
}

// ROT270: panel line p shows native column vx = 255 - (p - 8 * FIRST_ROW),
// panel column u native y u + TILEMAP_Y_OFFSET (bg1: + bg1_y). The bg
// planes are 64K x 256 of 32x32 tiles, one native tile column per 2 x
// TILE_ROWS map bytes; a column is a row of tiles across the panel, its
// top tile row on the line where tx & 31 == 31. A strip crosses at most
// two columns.
static const uint16_t MAP_COLS = 2048;

void HAL_HOT_CODE _1943::drawBg(const blit::Strip &strip, BgLayer layer) {
  const uint16_t tx = vxOfLine(strip.top) + (layer == BG1 ? video.bg1_x : video.bg2_x);
  int y = strip.top - (31 - (tx & 31));
  for (int col = tx >> 5; y < strip.top + blit::LINES; col = (col - 1) & (MAP_COLS - 1), y += 32) {
    if (layer == BG1) {
      drawBg1Column(strip, col, y);
    } else {
      drawBg2Column(strip, col, y);
    }
  }
}

// bg2 (sea): opaque, not scrolled along native y
void HAL_HOT_CODE _1943::drawBg2Column(const blit::Strip &strip, int col, int y) {
  const unsigned char *map = tilemap + BG2_MAP + 2 * col * TILE_ROWS;
  for (int trow = 0, x = -TILEMAP_Y_OFFSET; x < WIDTH; trow++, x += 32) {
    const uint8_t attr = map[2 * trow + 1];
    const blit::Cells<uint32_t> tile = {bg2_tiles[map[2 * trow] & BG2_CODE_MASK], 32, 32};
    blit::draw(strip, tile, x, y, tileFlip(attr), cmap_bg2[(attr >> 2) & 15], blit::ALL);
  }
}

// bg1 (clouds): pens whose lookup is 0x0F are transparent
void HAL_HOT_CODE _1943::drawBg1Column(const blit::Strip &strip, int col, int y) {
  const unsigned char *map = tilemap + 2 * col * TILE_ROWS;
  const int ty = TILEMAP_Y_OFFSET + video.bg1_y;
  int trow = (ty >> 5) & (TILE_ROWS - 1);
  for (int x = -(ty & 31); x < WIDTH; x += 32, trow = (trow + 1) & (TILE_ROWS - 1)) {
    const uint8_t attr = map[2 * trow + 1];
    const uint8_t color = (attr >> 2) & 15;
    const blit::Cells<uint32_t> tile = {bg1_tiles[map[2 * trow] | ((attr & 1) << 8)], 32, 32};
    blit::draw(strip, tile, x, y, tileFlip(attr), cmap_bg1[color], (uint16_t)~bg1_clear[color]);
  }
}

uint8_t _1943::tileFlip(uint8_t attr) {
  return ((attr & ATTR_FLIPX) ? FLIP_ROWS : FLIP_NONE) | ((attr & ATTR_FLIPY) ? FLIP_PIXELS : FLIP_NONE);
}

// bg1 pixel at panel line p, column u opaque (drawn over bg2)
bool HAL_HOT_CODE _1943::bg1Opaque(int p, int u) {
  if (!(video.d806 & D806_BG1)) {
    return false;
  }

  const uint16_t tx = vxOfLine(p) + video.bg1_x;
  const unsigned char *map = tilemap + 2 * (tx >> 5) * TILE_ROWS;
  const int ty = TILEMAP_Y_OFFSET + video.bg1_y + u;
  const int trow = (ty >> 5) & (TILE_ROWS - 1);
  const uint8_t attr = map[2 * trow + 1];
  const uint32_t *tile = bg1_tiles[map[2 * trow] | ((attr & 1) << 8)];

  const int r = (attr & ATTR_FLIPX) ? tx & 31 : 31 - (tx & 31);
  const int k = (attr & ATTR_FLIPY) ? 31 - (ty & 31) : ty & 31;
  const uint8_t pen = (tile[4 * r + (k >> 3)] >> ((k & 7) << 2)) & 15;
  return !((bg1_clear[(attr >> 2) & 15] >> pen) & 1);
}

// The first sprite to set a pixel claims it (MAME pri 0xff), even where a
// pen behind bg1 (spr_behind) leaves the bg1 pixel: no plain draw order.
void HAL_HOT_CODE _1943::drawSprites(const blit::Strip &strip) {
  memset(drawn, 0, sizeof(drawn));

  for (uint8_t n = 0; n < spr_count; n++) {
    const uint8_t *e = video.sprites[spr_list[n]];
    const int sx = e[3] - ((e[1] & SPR_SX_HI) << 4);
    const int top = vxOfLine(sx + 15);  // panel line of cell row 0
    const int first = strip.top > top ? strip.top - top : 0;
    const int last = strip.top + blit::LINES - top < 16 ? strip.top + blit::LINES - top : 16;
    if (first >= last) {
      continue;
    }

    const uint32_t *cells = sprite_gfx[e[0] | ((e[1] & SPR_CODE_HI) << 3)];
    const uint8_t color = e[1] & 15;
    const unsigned short *colors = cmap_sprites[color];
    const uint16_t behind = spr_behind[color];
    const int vy = e[2] - TILEMAP_Y_OFFSET;

    for (int r = first; r < last; r++) {
      const int l = top + r - strip.top;
      const uint32_t *row = cells + 2 * r;
      uint16_t *dst = frame_buffer + WIDTH * l;
      for (int i = 0; i < 16; i++) {
        const int u = vy + i;
        if (u < 0 || u >= WIDTH) {
          continue;
        }
        const uint32_t bit = 1u << (u & 31);
        const uint8_t pen = (row[i >> 3] >> ((i & 7) << 2)) & 15;
        if (!pen || (drawn[l][u >> 5] & bit)) {
          continue;
        }
        drawn[l][u >> 5] |= bit;
        if ((behind & (1 << pen)) && bg1Opaque(top + r, u)) {
          continue;
        }
        dst[u] = colors[pen];
      }
    }
  }
}

// fg text, not scrolled: strip row = char column 31 - (row - FIRST_ROW),
// panel column col = char row col + 2 (16 lines above the visible area)
void HAL_HOT_CODE _1943::drawChar(const blit::Strip &strip, int col) {
  const int row = strip.top >> 3;
  const uint16_t idx = (col + TILEMAP_Y_OFFSET / 8) * 32 + (31 - (row - FIRST_ROW));
  const uint8_t attr = memory[FG_ATTR + idx];
  const uint16_t code = memory[FG_CODE + idx] | ((attr & 0xe0) << 3);
  if (blank_chars[code >> 5] & (1u << (code & 31))) {
    return;
  }

  const blit::Cells<uint16_t> chr = {chars[code], 8, 8};
  blit::draw(strip, chr, 8 * col, strip.top, FLIP_NONE, cmap_chars[attr & 31], blit::SKIP_PEN0);
}

// layers bottom to top: bg2 (sea), bg1 (clouds), sprites, fg text
void HAL_HOT_CODE _1943::render_row(short row) {
  if (row < FIRST_ROW || row >= LAST_ROW) {
    return;
  }

  const blit::Strip strip(frame_buffer, WIDTH, 8 * row);
  if (video.d806 & D806_BG2) {
    drawBg(strip, BG2);
  }
  if (video.d806 & D806_BG1) {
    drawBg(strip, BG1);
  }

  if (spr_count) {
    drawSprites(strip);
  }

  if (!(video.c804 & C804_CHARS)) {
    return;
  }
  for (int col = 0; col < WIDTH / 8; col++) {
    drawChar(strip, col);
  }
}

#ifdef LED_PIN
// logo colors (quantized logos/1943.png)
static constexpr CRGB RED = CRGB(0xc60000);
static constexpr CRGB BLUE = CRGB(0x006abe);
static constexpr CRGB DARK_BLUE = CRGB(0x00417c);
static constexpr CRGB WHITE = CRGB(0xf7fbf7);

const CRGB _1943::MENU_LEDS[NUM_LEDS] = {DARK_BLUE, BLUE, RED, WHITE, RED, BLUE, DARK_BLUE};

// logo colors, red while the player's plane explodes
void _1943::gameLeds(CRGB *leds) {
  const bool flash = led_flash != 0;
  if (flash) {
    led_flash--;
  }
  ledSolidIf(leds, flash, LED_RED, MENU_LEDS);
}
#endif

// YM2203 FM plus the SSG parts, clipped
void HAL_HOT_CODE _1943::renderAudio(int16_t *out, int n) {
  int16_t ssg[AUDIO_CHUNK];
  renderFm(out, n);
  Ym2203::renderSsgBank(ym, ssg, n);
  audioAdd(out, ssg, n);
  audioClampAll(out, n, AUDIO_MAX);
}

#endif // GAME_1943
