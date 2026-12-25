#include "../../catalog.h"
#ifdef GAME_GUNSMOKE

#include "gunsmoke.h"
#include "../../emulation/z80_step.h"
#include "gunsmoke_rom.h"
#include "gunsmoke_sound.h"
#include "gunsmoke_chars.h"
#include "gunsmoke_bg.h"
#include "gunsmoke_sprites.h"
#include "gunsmoke_tilemap.h"
#include "gunsmoke_cmap.h"
#include "gunsmoke_dipswitches.h"

// main Z80 3 MHz: INST_PER_FRAME per quarter frame
static const uint16_t MAIN_STEPS = INST_PER_FRAME;
static const uint16_t ROM_END = 0x8000;
static const uint16_t BANK_END = 0xc000;
static const uint16_t BANK_SIZE = 0x4000;

// sound Z80: 3 MHz, IRQ 4 x per frame (MAME 4 * 60 Hz). The IRQ handler
// returns to an "EI; JR $-1" idle loop at $0070; stepping it is wasted.
// Skipped at the EI: the JR runs in the EI shadow, no IRQ before it.
static const uint16_t SOUND_ROM_END = 0x8000;
static const uint16_t SOUND_IRQS = 4;
static const uint16_t SOUND_STEPS = 12500 / 4; // 3 MHz / 240 Hz, >= 4 cycles each
static const uint16_t SOUND_IDLE_PC = 0x0070;
static const uint32_t FM_RATE = 24000;         // audio.cpp I2S rate
// output of a full-scale FM chip beside +-75 of an SSG voice (0..16382 on the
// chip): MAME routes FM / SSG 0.14 / 0.22
static const int32_t FM_PEAK = 191;
static const uint16_t YM_FIRST = 0xe000, YM_LAST = 0xe003;
static const uint16_t SOUND_LATCH = 0xc800;
static const uint8_t SND_PLAYER_DIED = 0x09; // sound latch: once per lost life

// $C804
static const uint8_t C804_BANK_SHIFT = 2;
static const uint8_t C804_BANK_MASK = 3;
static const uint8_t C804_CHARS = 0x80;

// $D806 layer enables, sprite bank 3 offset
static const uint8_t D806_SPRITE_BANK = 0x07;
static const uint8_t D806_BG = 0x10;
static const uint8_t D806_SPRITES = 0x20;

// bg map: 2048 x 8 tiles of 32x32, SCAN_COLS, 2 bytes each (code, attr);
// attr b0 code bit 8, b6 flip x, b7 flip y
static const uint16_t MAP_COLS = 2048;
static const uint8_t TILE_ROWS = 8;
static const uint8_t ATTR_CODE_HI = 0x01;
static const uint8_t ATTR_FLIPX = 0x40;
static const uint8_t ATTR_FLIPY = 0x80;

// native visible area -> tilemap: MAME scrolldx 128 / scrolldy 6 against
// the visible area x 128.., y 22..; sprites drawn at y + 6 the same way
static const int TILEMAP_Y_OFFSET = 16;

// sprite entries: 32 bytes, the first 4 are used: code, attr, y, x.
// attr b7-6 bank, b5 x bit 8 (subtracted), b4 flip y, b3-0 color.
// Bank 3 adds the $D806 offset; the codes wrap at the 2048 sprites.
static const uint8_t SPRITE_STRIDE = 32;
static const uint8_t SPR_CODE = 0, SPR_ATTR = 1, SPR_Y = 2, SPR_X = 3;
static const uint8_t SPR_SX_HI = 0x20;
static const uint8_t SPR_FLIPY = 0x10;
static const uint8_t SPR_COLOR = 0x0f;
static const uint8_t SPR_BANK_SHIFT = 6;
static const uint8_t SPR_BANK_EXTRA = 3;
static const uint16_t SPRITE_GFX = 2048;
static const int SPRITE_SIZE = 16;

// char attr: b7-5 code bits 9-7 (code = vram + (attr & 0xe0) << 2), b4-0 color
static const uint8_t CHAR_CODE_HI = 0xe0;
static const uint8_t CHAR_COLOR = 0x1f;

// $C000 SYSTEM, $C001 P1 (active low)
static const uint8_t SYS_START1 = 0x01;
static const uint8_t SYS_COIN1 = 0x40;
static const uint8_t P1_RIGHT = 0x01;
static const uint8_t P1_LEFT = 0x02;
static const uint8_t P1_DOWN = 0x04;
static const uint8_t P1_UP = 0x08;
static const uint8_t P1_FIRE_LEFT = 0x10;
static const uint8_t P1_FIRE_FORWARD = 0x20;
static const uint8_t P1_FIRE_RIGHT = 0x40;
static const uint8_t PORT_IDLE = 0xff;

// $C4C9-$C4CB: the game jumps through this table at the end of level 3
static const uint16_t PROTECTION_FIRST = 0xc4c9;
static const uint8_t PROTECTION[] = {0xff, 0x00, 0x00};

gunsmoke::gunsmoke()
  : gunsmoke_tilemap(gunsmoke_tilemap_blob),
    gunsmoke_chars(gunsmoke_chars_blob),
    gunsmoke_cmap_chars(gunsmoke_cmap_chars_blob),
    gunsmoke_cmap_bg(gunsmoke_cmap_bg_blob),
    gunsmoke_cmap_sprites(gunsmoke_cmap_sprites_blob),
    gunsmoke_pen_masks(gunsmoke_pen_masks_blob),
    gunsmoke_rom_fixed(gunsmoke_rom_fixed_blob),
    gunsmoke_rom_p01(gunsmoke_rom_p01_blob),
    gunsmoke_rom_p23(gunsmoke_rom_p23_blob),
    gunsmoke_sound(gunsmoke_sound_blob),
    gunsmoke_bg(gunsmoke_bg_blob),
    gunsmoke_sprites(gunsmoke_sprites_blob) {
  tilemap = gunsmoke_tilemap.data();
  chars = gunsmoke_chars.data();
  cmap_chars = gunsmoke_cmap_chars.data();
  cmap_bg = gunsmoke_cmap_bg.data();
  cmap_sprites = gunsmoke_cmap_sprites.data();
  char_clear = gunsmoke_pen_masks.data();
  rom_fixed = gunsmoke_rom_fixed.data();
  const uint8_t *p01 = gunsmoke_rom_p01.data(), *p23 = gunsmoke_rom_p23.data();
  for (uint8_t b = 0; b < ROM_PAGES; b++) {
    rom_page[b] = (b < ROM_PAGES / 2 ? p01 : p23) + (b % (ROM_PAGES / 2)) * BANK_SIZE;
  }
  sound_rom = gunsmoke_sound.data();
  bg_tiles = gunsmoke_bg.data();
  sprite_gfx = gunsmoke_sprites.data();

  // chars drawn in pen 0 only: skipped where pen 0 is transparent
  for (uint16_t c = 0; c < gunsmoke_chars.size(); c++) {
    bool blank = true;
    for (int r = 0; r < 8; r++) {
      blank = blank && chars[c][r] == 0;
    }
    if (blank) {
      blank_chars[c >> 5] |= 1u << (c & 31);
    }
  }
}

void gunsmoke::reset() {
  machineBase::reset();
  c804 = 0;
  d806 = 0;
  memset(scroll, 0, sizeof(scroll));
  sound_latch = 0;
  irq_pending = false;
  ym[0].reset();
  ym[1].reset();
  fm[0].reset();
  fm[1].reset();
  mapBank();
}

// Main CPU: ROM, the bank window 8000-bfff (remapped on the c804 write),
// fg RAM and work + sprite RAM through the map; scroll registers and I/O
// are left for ioRead / ioWrite. Sound CPU: ROM and RAM.
void gunsmoke::start() {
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

void gunsmoke::mapBank() {
  maps[0].mapRead(ROM_END, BANK_END - 1, rom_page[(c804 >> C804_BANK_SHIFT) & C804_BANK_MASK]);
}

unsigned char HAL_HOT_CODE gunsmoke::ioRead(unsigned short Addr) {
  if (current_cpu) {
    return rdSound(Addr);
  }
  if (Addr >= 0xd800 && Addr <= 0xd802) {
    return scroll[Addr - 0xd800];
  }
  return rdInput(Addr);
}

// The single FIRE button shoots where the stick points sideways
static uint8_t aimedFire(unsigned int keys) {
  if (keys & BUTTON_LEFT) {
    return P1_FIRE_LEFT;
  }
  if (keys & BUTTON_RIGHT) {
    return P1_FIRE_RIGHT;
  }
  return P1_FIRE_FORWARD;
}

unsigned char gunsmoke::rdInput(unsigned short Addr) {
  const unsigned int keys = input->buttons_get();
  switch (Addr) {
    case 0xc000: { // SYSTEM: b3 VBLANK (unconnected, high)
      unsigned char v = PORT_IDLE;
      if (keys & BUTTON_COIN) { // level: the game debounces it
        v &= ~SYS_COIN1;
      }
      if (keys & BUTTON_START) {
        v &= ~SYS_START1;
      }
      return v;
    }
    case 0xc001: { // P1: three fire buttons, FIRE aims with the stick
      unsigned char v = PORT_IDLE;
      if (keys & BUTTON_RIGHT) {
        v &= ~P1_RIGHT;
      }
      if (keys & BUTTON_LEFT) {
        v &= ~P1_LEFT;
      }
      if (keys & BUTTON_DOWN) {
        v &= ~P1_DOWN;
      }
      if (keys & BUTTON_UP) {
        v &= ~P1_UP;
      }
      if (keys & BUTTON_L1) {
        v &= ~P1_FIRE_LEFT;
      }
      if (keys & BUTTON_FIRE) {
        v &= ~aimedFire(keys);
      }
      if (keys & BUTTON_R1) {
        v &= ~P1_FIRE_RIGHT;
      }
      return v;
    }
    case 0xc003:
      return GUNSMOKE_DIP_A;
    case 0xc004:
      return GUNSMOKE_DIP_B;
  }
  if (Addr >= PROTECTION_FIRST && Addr < PROTECTION_FIRST + sizeof(PROTECTION)) {
    return PROTECTION[Addr - PROTECTION_FIRST];
  }
  return PORT_IDLE;
}

void HAL_HOT_CODE gunsmoke::ioWrite(unsigned short Addr, unsigned char Value) {
  if (current_cpu) {
    wrSound(Addr, Value);
    return;
  }
  if (Addr >= 0xd800 && Addr <= 0xd802) {
    scroll[Addr - 0xd800] = Value;
    return;
  }

  switch (Addr) {
    case SOUND_LATCH:
#ifdef LED_PIN
      if (Value == SND_PLAYER_DIED) {
        led_flash = LED_FLASH_FRAMES;
      }
#endif
      sound_latch = Value;
      game_started = 1; // first command comes right after the boot test
      return;
    case 0xc804: // also coin counters, flip (upright: unused), sound reset (ignored by MAME)
      c804 = Value;
      mapBank();
      return;
    case 0xd806:
      d806 = Value;
      return;
  }
}

unsigned char gunsmoke::rdSound(unsigned short Addr) {
  return Addr == SOUND_LATCH ? sound_latch : 0x00;
}

// $E000/$E001 YM2203 #1, $E002/$E003 #2: even = address, odd = data.
// Both YM2203 ports go to the chip (Ym2203: SSG registers 0-15, FM queue
// for the rest). The game sets prescaler 1/3: SSG 750 kHz (AY_INC).
void HAL_HOT_CODE gunsmoke::wrSound(unsigned short Addr, unsigned char Value) {
  if (Addr < YM_FIRST || Addr > YM_LAST) {
    return;
  }

  const uint8_t chip = (Addr >> 1) & 1;
  if (!(Addr & 1)) {
    ym[chip].writeAddress(Value);
    return;
  }
  ym[chip].writeData(Value);
}

void gunsmoke::runSound() {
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

void gunsmoke::run_frame() {
  for (int q = 0; q < SOUND_IRQS; q++) {
    selectCpu(0, maps[0]);
    for (int i = 0; i < MAIN_STEPS; i++) {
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

void gunsmoke::latchVideo() {
  vblank.publish([this](VideoState &v) {
    for (uint8_t s = 0; s < SPRITES; s++) {
      memcpy(v.sprites[s], memory + SPRITE_RAM + SPRITE_STRIDE * s, sizeof(v.sprites[s]));
    }
    v.scroll_x = scroll[0] | (scroll[1] << 8);
    v.scroll_y = scroll[2];
    v.c804 = c804;
    v.d806 = d806;
  });
}

// MAME draws entry 127 first, so entry 0 lands on top: the first sprite to
// cover a pixel keeps it, the list stays in entry order
void gunsmoke::prepare_frame() {
  vblank.read(video);

  spr_count = 0;
  if (!(video.d806 & D806_SPRITES)) {
    return;
  }
  for (uint8_t s = 0; s < SPRITES; s++) {
    const uint8_t *e = video.sprites[s];
    const int sx = e[SPR_X] - ((e[SPR_ATTR] & SPR_SX_HI) << 3);
    const int vy = e[SPR_Y] - TILEMAP_Y_OFFSET;
    if (sx <= -SPRITE_SIZE || vy <= -SPRITE_SIZE || vy >= WIDTH) {
      continue;
    }
    spr_list[spr_count++] = s;
  }
}

// ROT270: panel line p shows native column vx = 255 - (p - 8 * FIRST_ROW),
// panel column u native y u + TILEMAP_Y_OFFSET + scroll_y. The bg is 64K x
// 256 of 32x32 tiles, one native tile column per 2 x TILE_ROWS map bytes; a
// column is a row of tiles across the panel, its top tile row on the line
// where tx & 31 == 31. A strip crosses at most two columns.
void HAL_HOT_CODE gunsmoke::drawBg(const blit::Strip &strip) {
  const uint16_t tx = vxOfLine(strip.top) + video.scroll_x;
  int y = strip.top - (31 - (tx & 31));
  for (int col = tx >> 5; y < strip.top + blit::LINES; col = (col - 1) & (MAP_COLS - 1), y += 32) {
    drawBgColumn(strip, col, y);
  }
}

void HAL_HOT_CODE gunsmoke::drawBgColumn(const blit::Strip &strip, int col, int y) {
  const unsigned char *map = tilemap + 2 * col * TILE_ROWS;
  const int ty = TILEMAP_Y_OFFSET + video.scroll_y;
  int trow = (ty >> 5) & (TILE_ROWS - 1);
  for (int x = -(ty & 31); x < WIDTH; x += 32, trow = (trow + 1) & (TILE_ROWS - 1)) {
    const uint8_t attr = map[2 * trow + 1];
    const blit::Cells<uint32_t> tile = {bg_tiles[map[2 * trow] | ((attr & ATTR_CODE_HI) << 8)], 32, 32};
    blit::draw(strip, tile, x, y, tileFlip(attr), cmap_bg[(attr >> 2) & 15], blit::ALL);
  }
}

uint8_t gunsmoke::tileFlip(uint8_t attr) {
  return ((attr & ATTR_FLIPX) ? FLIP_ROWS : FLIP_NONE) | ((attr & ATTR_FLIPY) ? FLIP_PIXELS : FLIP_NONE);
}

// The first sprite to set a pixel claims it. Native flip y mirrors the cell
// columns (the cells are turned onto the panel).
void HAL_HOT_CODE gunsmoke::drawSprites(const blit::Strip &strip) {
  memset(drawn, 0, sizeof(drawn));

  for (uint8_t n = 0; n < spr_count; n++) {
    const uint8_t *e = video.sprites[spr_list[n]];
    const uint8_t attr = e[SPR_ATTR];
    const int sx = e[SPR_X] - ((attr & SPR_SX_HI) << 3);
    const int top = vxOfLine(sx + SPRITE_SIZE - 1);  // panel line of cell row 0
    const int first = strip.top > top ? strip.top - top : 0;
    const int last = strip.top + blit::LINES - top < SPRITE_SIZE ? strip.top + blit::LINES - top : SPRITE_SIZE;
    if (first >= last) {
      continue;
    }

    uint16_t bank = attr >> SPR_BANK_SHIFT;
    if (bank == SPR_BANK_EXTRA) {
      bank += video.d806 & D806_SPRITE_BANK;
    }
    const uint32_t *cells = sprite_gfx[(e[SPR_CODE] | (bank << 8)) & (SPRITE_GFX - 1)];
    const unsigned short *colors = cmap_sprites[attr & SPR_COLOR];
    const bool flip_y = attr & SPR_FLIPY;
    const int vy = e[SPR_Y] - TILEMAP_Y_OFFSET;

    for (int r = first; r < last; r++) {
      const int l = top + r - strip.top;
      const uint32_t *row = cells + 2 * r;
      uint16_t *dst = frame_buffer + WIDTH * l;
      for (int i = 0; i < SPRITE_SIZE; i++) {
        const int u = vy + i;
        if (u < 0 || u >= WIDTH) {
          continue;
        }
        const uint32_t bit = 1u << (u & 31);
        if (drawn[l][u >> 5] & bit) {
          continue;
        }
        const int c = flip_y ? SPRITE_SIZE - 1 - i : i;
        const uint8_t pen = (row[c >> 3] >> ((c & 7) << 2)) & 15;
        if (!pen) {
          continue;
        }
        drawn[l][u >> 5] |= bit;
        dst[u] = colors[pen];
      }
    }
  }
}

// fg text, not scrolled: strip row = char column 31 - (row - FIRST_ROW),
// panel column col = char row col + 2 (16 lines above the visible area)
void HAL_HOT_CODE gunsmoke::drawChar(const blit::Strip &strip, int col) {
  const int row = strip.top >> 3;
  const uint16_t idx = (col + TILEMAP_Y_OFFSET / 8) * 32 + (31 - (row - FIRST_ROW));
  const uint8_t attr = memory[FG_ATTR + idx];
  const uint16_t code = memory[FG_CODE + idx] | ((attr & CHAR_CODE_HI) << 2);
  const unsigned short clear = char_clear[attr & CHAR_COLOR];
  if ((blank_chars[code >> 5] & (1u << (code & 31))) && (clear & 1)) {
    return;
  }

  const blit::Cells<uint16_t> chr = {chars[code], 8, 8};
  blit::draw(strip, chr, 8 * col, strip.top, FLIP_NONE, cmap_chars[attr & CHAR_COLOR], (uint16_t)~clear);
}

// layers bottom to top: bg, sprites, fg text
void HAL_HOT_CODE gunsmoke::render_row(short row) {
  if (row < FIRST_ROW || row >= LAST_ROW) {
    return;
  }

  const blit::Strip strip(frame_buffer, WIDTH, 8 * row);
  if (video.d806 & D806_BG) {
    drawBg(strip);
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
// logo colors (quantized logos/gunsmoke.png)
static constexpr CRGB OCHRE = CRGB(0xcc9900);
static constexpr CRGB YELLOW = CRGB(0xeecc00);
static constexpr CRGB RED = CRGB(0xee0000);
static constexpr CRGB CREAM = CRGB(0xeeee99);

const CRGB gunsmoke::MENU_LEDS[NUM_LEDS] = {OCHRE, YELLOW, RED, CREAM, RED, YELLOW, OCHRE};

// logo colors, red while the player is hit
void gunsmoke::gameLeds(CRGB *leds) {
  const bool flash = led_flash != 0;
  if (flash) {
    led_flash--;
  }
  ledSolidIf(leds, flash, LED_RED, MENU_LEDS);
}
#endif

void HAL_HOT_CODE gunsmoke::renderFm(int16_t *out, int n) {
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

// YM2203 FM plus the SSG parts, clipped
void HAL_HOT_CODE gunsmoke::renderAudio(int16_t *out, int n) {
  int16_t ssg[AUDIO_CHUNK];
  renderFm(out, n);
  Ym2203::renderSsgBank(ym, ssg, n);
  audioAdd(out, ssg, n);
  audioClampAll(out, n, AUDIO_MAX);
}

#endif // GAME_GUNSMOKE
