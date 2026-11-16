// ============================================================================
// machines/tron/tron.cpp
//
// Tron (Bally Midway 1982), MAME midway/mcr.cpp, mcr_v.cpp: the MCR 90010
// CPU board's memory map and video on mcrBoard (mcr_board.h), and the
// game's controls.
// ============================================================================
#include "../../catalog.h"
#if defined(GAME_TRON) || defined(GAME_SHOLLOW)

#include "tron.h"
#include "../../emulation/input.h"
#ifdef GAME_TRON
#include "tron_rom.h"
#include "tron_snd_rom.h"
#include "tron_tilemap.h"
#include "tron_spritemap.h"
#include "tron_ssio_prom.h"
#endif

static const uint16_t ROM_END = 0xc000;
static const uint16_t NVRAM_END = 0xe000;
static const uint16_t SPRITE_MASK = 0x01ff;
static const uint16_t VIDEO_MASK = 0x07ff;
static const uint16_t VIDEO_SELECT = 0x0800;  // e800 vs e000 in 0xe000-0xffff
static const uint16_t PALETTE_AREA = 0x0780;  // video RAM offsets 780-7ff

// 19.968 MHz / 8 main CPU per 60 Hz field, SSIO ROM 3 x 4 KB, no frame
// wait skip, CTC clocked every instruction
const mcrBoard::Layout tron::LAYOUT = {
    /*main_cycles*/ 41600, /*sound_rom_size*/ 0x3000,
    /*wait_pc*/ 0, /*wait_flag*/ 0, /*wait_cycles*/ 0, /*ctc_batch*/ 1};

// SSIO IP0 / IP2, active low
static const uint8_t IP0_COIN = 0x01, IP0_START = 0x04, IP0_FIRE = 0x10;
static const uint8_t IP2_LEFT = 0x01, IP2_RIGHT = 0x02, IP2_UP = 0x04, IP2_DOWN = 0x08;

// game RAM: aim angle 0-35 (c405, see tron_aim.h)
static const uint16_t RAM_AIM_ANGLE = 0x0405;

static const int PANEL_TOP = 16;  // first panel row of native X 0
static const int SPRITE_CODES = 64, SPRITE_VARIANTS = 4;

#ifdef GAME_TRON
tron::tron()
  : tron(tron_rom_blob, tron_snd_rom_blob, tron_tilemap_blob, tron_spritemap_blob,
         tron_ssio_duty_gain) { }
#endif

tron::tron(const FlashAsset<unsigned char, COMPRESSED> &mainBlob,
           const FlashAsset<unsigned char, COMPRESSED> &soundBlob,
           const FlashAsset<uint32_t[8], COMPRESSED> &tileBlob,
           const FlashAsset<uint32_t[32], COMPRESSED> &spriteBlob,
           const uint8_t *ssioGain)
  : mcrBoard(LAYOUT, ssioGain),
    tron_rom(mainBlob), tron_snd_rom(soundBlob), tron_tilemap(tileBlob), tron_spritemap(spriteBlob) {
  main_rom = tron_rom.data();
  sound_rom = tron_snd_rom.data();
  tiles = tron_tilemap.data();
  sprite_gfx = tron_spritemap.data();

  for (int n = 0; n < SPRITE_CODES; n++) {
    uint32_t any = 0;
    for (int v = 0; v < SPRITE_VARIANTS; v++) {
      for (int k = 0; k < 32; k++) {
        any |= sprite_gfx[v * SPRITE_CODES + n][k];
      }
    }
    if (!any) {
      blank_sprites |= (uint64_t)1 << n;
    }
  }
}

void tron::reset() {
  mcrBoard::reset();
  aim = TronAim();
}

// ── main Z80 ──

// Main CPU: ROM, NVRAM (2 KB, mirrored up to 0xdfff) and video RAM (with
// its mirror at 0xf800); video RAM writes only in the page without the
// palette area. Sprite RAM (512 bytes, mirrored inside a page) and palette
// writes stay with ioRead / ioWrite.
void tron::start() {
  static const uint32_t VIDEO_STEP = 2 * VIDEO_SELECT;  // e800, f800

  mcrBoard::start();
  maps[0].mapRead(0x0000, ROM_END - 1, main_rom);
  for (uint32_t a = ROM_END; a < NVRAM_END; a += NVRAM_MASK + 1) {
    maps[0].mapRead(a, a + NVRAM_MASK, memory + MCR_MEM_NVRAM);
    maps[0].mapWrite(a, a + NVRAM_MASK, memory + MCR_MEM_NVRAM);
  }
  for (uint32_t a = NVRAM_END | VIDEO_SELECT; a < 0x10000; a += VIDEO_STEP) {
    maps[0].mapRead(a, a + VIDEO_MASK, memory + MCR_MEM_VIDEO);
    maps[0].mapWrite(a, a + Z80Map::PAGE_BYTES - 1, memory + MCR_MEM_VIDEO);
  }
  static_assert(PALETTE_AREA >= Z80Map::PAGE_BYTES, "palette area must stay unmapped");
}

unsigned char tron::ioRead(unsigned short Addr) {
  if (current_cpu == 1) {
    return ssio.rd(Addr);
  }
  if (Addr & VIDEO_SELECT) {
    return memory[MCR_MEM_VIDEO + (Addr & VIDEO_MASK)];
  }
  return memory[MCR_MEM_SPRITES + (Addr & SPRITE_MASK)];
}

void tron::ioWrite(unsigned short Addr, unsigned char Value) {
  if (current_cpu == 1) {
    ssio.wr(Addr, Value);
    return;
  }
  if (Addr < NVRAM_END) {
    return;  // ROM (NVRAM writes are mapped)
  }
  if (!(Addr & VIDEO_SELECT)) {
    memory[MCR_MEM_SPRITES + (Addr & SPRITE_MASK)] = Value;
    return;
  }

  const uint16_t off = Addr & VIDEO_MASK;
  memory[MCR_MEM_VIDEO + off] = Value;

  // the top 0x80 bytes also write the palette: color off / 2, bit 8 = off & 1
  if ((off & PALETTE_AREA) == PALETTE_AREA) {
    palette9[(off >> 1) & (COLORS - 1)] = Value | ((off & 1) << 8);
  }
}

void tron::update_controls() {
  aim.update(input->buttons_get(), memory[MCR_MEM_NVRAM + RAM_AIM_ANGLE]);
}

// SSIO input ports 0-4 (mirror 0x18)
uint8_t tron::read_input(uint8_t n) {
  const unsigned int keys = input->buttons_get();
  uint8_t v = 0xff;
  switch (n) {
  case 0:
    if (keys & BUTTON_COIN) {
      v &= ~IP0_COIN;
    }
    if (keys & BUTTON_START) {
      v &= ~IP0_START;
    }
    if (keys & BUTTON_FIRE) {
      v &= ~IP0_FIRE;
    }
    return v;
  case 1:
    return aim.dial();
  case 2:
    // the stick as the player sees it: not rotated with the screen
    if (keys & BUTTON_LEFT) {
      v &= ~IP2_LEFT;
    }
    if (keys & BUTTON_RIGHT) {
      v &= ~IP2_RIGHT;
    }
    if (keys & BUTTON_UP) {
      v &= ~IP2_UP;
    }
    if (keys & BUTTON_DOWN) {
      v &= ~IP2_DOWN;
    }
    return v;
  case 3:
    return TRON_IP3;
  case 4:
    return aim.dial();  // player 2 dial (0x0289 reads it for player 2), same controls
  default:
    return 0xff;
  }
}

// ── video core ──

void tron::prepare_frame(void) {
  mcrBoard::prepare_frame();

  // sprites that can show: half-res position, non-blank code
  active_sprites = 0;
  for (int offs = 0; offs < SPRITE_BYTES; offs += 4) {
    const uint8_t *sr = video.sprites + offs;
    const uint8_t code = sr[1] & 0x3f;
    if ((blank_sprites >> code) & 1) {
      continue;
    }
    sprite_S &s = sprite[active_sprites++];
    s.x = (uint8_t)(sr[2] - 4);    // MAME (sr[2] - 4) * 2 & 0x1ff, halved
    s.y = (uint8_t)(240 - sr[0]);  // MAME (240 - sr[0]) * 2 & 0x1ff, halved
    s.flip_x = (sr[1] >> 6) & 1;
    s.flip_y = (sr[1] >> 7) & 1;
    // sampling variant (romconv): px = hflip, py = !vflip
    s.code = code + SPRITE_CODES * ((!s.flip_y << 1) | s.flip_x);
  }
}

// One strip = native tile column tx (8 native X = 8 panel rows). Tile row
// ty covers panel columns 232 - 8 * ty .. +7; native flipx mirrors the
// strip rows, flipy the columns. cat gets each column's sprite color bank.
void tron::render_tiles(const blit::Strip &strip, int tx) {
  for (int ty = 0; ty < TILE_ROWS; ty++) {
    const uint8_t *t = video.tiles + (ty * TILE_COLS + tx) * 2;
    const uint16_t w = t[0] | (t[1] << 8);
    const uint8_t flip = (((w >> 9) & 1) ? FLIP_ROWS : FLIP_NONE) |
                         (((w >> 10) & 1) ? FLIP_PIXELS : FLIP_NONE);
    const int col = OUT_WIDTH - 8 - ty * 8;

    memset(cat + col, ((w >> 14) & 3) << 4, 8);
    const blit::Cells<uint32_t> tile = {tiles[w & 0x1ff], 8, 8};
    blit::draw(strip, tile, col, strip.top, flip, video.pal + ((w >> 11) & 3) * 16, blit::ALL);
  }
}

// MAME ORs the sprite pens together and with the tile's sprite color bank;
// a pixel shows where the low 3 bits are set. Positions wrap at 256.
void tron::render_sprites(int tx) {
  const int x0 = tx * 8;
  bool any = false;
  memset(orbuf, 0, sizeof(orbuf));

  for (int i = 0; i < active_sprites; i++) {
    const sprite_S &s = sprite[i];
    for (int r = 0; r < 8; r++) {
      const int sx = (x0 + r - s.x) & 0xff;  // native x inside the sprite
      if (sx >= 16) {
        continue;
      }
      const uint32_t *bits = sprite_gfx[s.code] + 2 * (s.flip_x ? 15 - sx : sx);
      if (!(bits[0] | bits[1])) {
        continue;
      }
      any = true;
      for (int j = 0; j < 16; j++) {
        const int y = (s.y + j) & 0xff;  // native Y
        if (y >= OUT_WIDTH) {
          continue;
        }
        const int c = s.flip_y ? j : 15 - j;  // data column of native y j
        const uint8_t pen = (bits[c >> 3] >> (4 * (c & 7))) & 15;
        orbuf[r][OUT_WIDTH - 1 - y] |= pen;
      }
    }
  }
  if (!any) {
    return;
  }

  for (int r = 0; r < 8; r++) {
    uint16_t *dst = frame_buffer + r * OUT_WIDTH;
    for (int c = 0; c < OUT_WIDTH; c++) {
      const uint8_t o = orbuf[r][c];
      if (o & 7) {
        dst[c] = video.pal[cat[c] | o];
      }
    }
  }
}

void tron::render_row(short row) {
  const int tx = row - PANEL_TOP / 8;
  if (tx < 0 || tx >= TILE_COLS) {
    memset(frame_buffer, 0, OUT_WIDTH * 8 * sizeof(uint16_t));
    return;
  }
  const blit::Strip strip(frame_buffer, OUT_WIDTH, 8 * row);
  render_tiles(strip, tx);
  render_sprites(tx);
}

#ifdef LED_PIN
// logo colors (quantized logos/tron.png): dark blue, silver, red
static constexpr CRGB TRON_LED_BLUE(0x000049), TRON_LED_SILVER(0xbeb0bc), TRON_LED_RED(0x910021);

const CRGB tron::MENU_LEDS[NUM_LEDS] = {
    TRON_LED_BLUE, TRON_LED_RED, TRON_LED_SILVER, TRON_LED_SILVER,
    TRON_LED_SILVER, TRON_LED_RED, TRON_LED_BLUE};

// red flash on each new sound command (shots, crashes, stage events)
void tron::gameLeds(CRGB *leds) {
  ledSolidIf(leds, led_flash, TRON_LED_RED, MENU_LEDS);
}
#endif

#endif
