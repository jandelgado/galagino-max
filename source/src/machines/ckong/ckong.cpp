#include "../../catalog.h"
#ifdef GAME_CKONG

#include "ckong.h"
#include "ckong_dipswitches.h"
#include "ckong_logo.h"
#include "ckong_rom.h"
#include "ckong_samples_rom.h"
#include "ckong_tiles.h"
#include "ckong_sprites.h"
#include "ckong_big_tiles.h"
#include "ckong_cmap.h"
#include "../tileaddr.h"
#include "../../emulation/input.h"
#include "../../emulation/z80_step.h"

static const int32_t CYCLES_PER_FRAME = 3072000 / 60;

// render strip width (renderWidth())
static const int16_t STRIP_W = 224;
static const uint8_t TILE_COLS = 28;
static const uint8_t FIRST_ROW = 2, END_ROW = 34;  // panel rows of the picture

static const uint8_t TILE = 8, SPRITE = 16;
static const uint8_t BIG_TILES = 16;
static const int16_t BIG_SIZE = BIG_TILES * TILE;
static const int16_t BIG_WRAP = 256;
static const uint8_t BIG_COLORS = 16;  // first in the colormap

// tile attribute (color RAM)
static const uint8_t ATTR_COLOR = 0x0f;
static const uint8_t ATTR_FLIP_SHIFT = 6;
static const uint16_t NEXT_TILE = 0x20;

// AY registers of the sample pages
static const uint8_t AY_PORT_A = 14, AY_PORT_B = 15;

ckong::ckong()
  : ckong_rom(ckong_rom_blob),
    ckong_samples(ckong_samples_blob),
    ckong_tiles(ckong_tiles_blob),
    ckong_sprites(ckong_sprites_blob),
    ckong_big_tiles(ckong_big_tiles_blob) {
  // the first use is on the audio and video core: unpack here, not mid-frame
  ckong_tiles.data();
  ckong_sprites.data();
  ckong_big_tiles.data();
  samples.init(ckong_samples.data());
}

void ckong::start() {
  static_assert(RAM_END <= RAMSIZE, "RAMSIZE is too low");

  map.mapRead(0x0000, 0x4fff, ckong_rom.data());
  map.mapRead(0x6000, 0x6bff, memory + RAM_OFS);
  map.mapWrite(0x6000, 0x6bff, memory + RAM_OFS);
  map.mapRead(0x8000, 0x83ff, memory + RAM2_OFS);
  map.mapWrite(0x8000, 0x83ff, memory + RAM2_OFS);
  map.mapRead(0x8800, 0x8bff, memory + BIG_OFS);
  map.mapWrite(0x8800, 0x8bff, memory + BIG_OFS);
  for (uint16_t base = 0x9000; base < 0x9800; base += 0x400) {
    map.mapRead(base, base + 0x3ff, memory + VRAM_OFS);
    map.mapWrite(base, base + 0x3ff, memory + VRAM_OFS);
  }
  map.mapRead(0x9800, 0x9bff, memory + OBJ_OFS);
  map.mapWrite(0x9800, 0x9bff, memory + OBJ_OFS);
  selectCpu(0, map);
}

void ckong::reset() {
  mappedZ80::reset();
  ay.reset();
  samples.reset();
}

uint8_t ckong::portP1() const {
  const unsigned int keymask = input->buttons_get();
  uint8_t in = 0;
  if (keymask & BUTTON_FIRE)  in |= 0x08;
  if (keymask & BUTTON_UP)    in |= 0x10;
  if (keymask & BUTTON_DOWN)  in |= 0x20;
  if (keymask & BUTTON_LEFT)  in |= 0x40;
  if (keymask & BUTTON_RIGHT) in |= 0x80;
  return in;
}

uint8_t ckong::portSystem() const {
  const unsigned int keymask = input->buttons_get();
  uint8_t in = 0xff;  // active low
  if (keymask & BUTTON_COIN)  in &= ~0x01;
  if (keymask & BUTTON_START) in &= ~0x04;
  return in;
}

unsigned char ckong::ioRead(unsigned short addr) {
  if ((addr & 0xfc00) == 0x9c00) {
    return memory[COLOR_OFS + colorOfs(addr)];
  }

  switch (addr & 0xf800) {
    case 0xa000: return portP1();
    case 0xb000: return CKONG_DIP;
    case 0xb800: return portSystem();
    default:     return 0x00;
  }
}

void ckong::ioWrite(unsigned short addr, unsigned char value) {
  if ((addr & 0xfc00) == 0x9c00) {
    memory[COLOR_OFS + colorOfs(addr)] = value;
    return;
  }

  switch (addr & 0xf800) {
    case 0xa000: writeLatch(addr & 7, value & 1); return;
    case 0xa800: samples.setRate(value); return;
    case 0xb000: samples.setVolume(value); return;
  }
}

void ckong::writeLatch(uint8_t bit, bool on) {
  switch (bit) {
    case 0:
      irq_enable[0] = on;
      game_started = 1;  // first written when the boot is done
      return;

    case 4:
      samples.setTrigger(on, ay.read(AY_PORT_A), ay.read(AY_PORT_B));
      return;
  }
}

void ckong::outZ80(unsigned short port, unsigned char value) {
  switch (port & 0xff) {
    case 0x08:
      ayAddress = value;
      return;

    case 0x09:
      if (ayAddress < Ay8910::REG_COUNT) {
        ay.write(ayAddress, value);
      }
      return;
  }
}

unsigned char ckong::inZ80(unsigned short port) {
  if ((port & 0xff) != 0x0c || ayAddress >= Ay8910::REG_COUNT) {
    return 0x00;
  }
  return ay.read(ayAddress);
}

void ckong::renderAudio(int16_t *out, int n) {
  ay.render(out, n);
  samples.mix(out, n);
  audioClampAll(out, n, AUDIO_MAX);
}

void ckong::run_frame() {
  cycles += CYCLES_PER_FRAME;
  while (cycles > 0) {
    cycles -= z80StepCycles(cpu[0]);
  }

  vblank.publish([this](VideoState &v) {
    const uint8_t *obj = memory + OBJ_OFS;
    memcpy(v.vram, memory + VRAM_OFS, sizeof(v.vram));
    memcpy(v.color, memory + COLOR_OFS, sizeof(v.color));
    memcpy(v.big, memory + BIG_OFS, sizeof(v.big));
    memcpy(v.scroll, obj + SCROLL_OFS, sizeof(v.scroll));
    memcpy(v.sprites, obj + SPRITE_OFS, sizeof(v.sprites));
    memcpy(v.bigCtrl, obj + BIG_CTRL_OFS, sizeof(v.bigCtrl));
  });

  if (irq_enable[0]) {
    IntZ80(&cpu[0], INT_NMI);
  }
}

void ckong::prepare_frame() {
  vblank.read(video);

  // MAME cclimber_draw_bigsprite: the screen's x flip leaves the big sprite
  // alone, its y flip turns it. Native edges: x 0x88 - ctrl[3], y ctrl[2].
  const uint8_t *ctrl = video.bigCtrl;
  const uint8_t x = 0x88 - ctrl[3];
  big.behind = ctrl[0] & 1;
  big.y = 144 - x;
  big.x = ctrl[2] - 16;
  big.flip = (ctrl[1] & 0x10 ? FLIP_NONE : FLIP_ROWS) | (ctrl[1] & 0x20 ? FLIP_PIXELS : FLIP_NONE);
}

void ckong::drawTiles(const blit::Strip &strip, short row) const {
  const uint8_t scroll = video.scroll[row - FIRST_ROW];

  // the row moves right by scroll pixels: scroll / 8 tiles further in video
  // RAM (32 bytes a tile), the rest in pixels. Column -1 is the tile entering
  // at the left edge.
  const uint16_t shift = (scroll & ~7) << 2;
  const uint8_t sub = scroll & 7;
  for (int col = sub ? -1 : 0; col < TILE_COLS; col++) {
    const uint16_t first = col >= 0 ? tileaddr[row][col] : tileaddr[row][0] + NEXT_TILE;
    uint16_t addr = (first + shift) & 0x3ff;

    // bit 0: native x = panel rows, bit 1: native y = pixels, which also
    // swaps the two tiles of a pair
    const uint8_t attr = video.color[colorOfs(addr)];
    const uint8_t flip = attr >> ATTR_FLIP_SHIFT;
    if (flip & FLIP_PIXELS) {
      addr ^= NEXT_TILE;
    }

    const uint16_t code = video.vram[addr] | (attr & 0x20) << 3 | (attr & 0x10) << 5;
    const blit::Cells<uint16_t> tile = {ckong_tiles.data()[code], TILE, TILE};
    blit::draw(strip, tile, TILE * col + sub, strip.top, flip, ckong_colormap[attr & ATTR_COLOR],
               blit::SKIP_PEN0);
  }
}

void ckong::drawSprites(const blit::Strip &strip) const {
  // base[0]=code|flips  base[1]=color|code  base[2]=Y  base[3]=X, the first in front
  for (int s = SPRITES - 1; s >= 0; s--) {
    const uint8_t *base = video.sprites + SPRITE_BYTES * s;
    const int16_t x = base[2] - 16;
    const int16_t y = base[3] + 15;
    if (y >= strip.top + blit::LINES || y + SPRITE <= strip.top) {
      continue;
    }

    const uint8_t code = (base[0] & 0x3f) | (base[1] & 0x20) << 1 | (base[1] & 0x10) << 3;
    const blit::Cells<uint16_t> cells = {ckong_sprites.data()[code], SPRITE, SPRITE};
    blit::draw(strip, cells, x, y, base[0] >> 6, ckong_colormap[base[1] & 0x0f], blit::SKIP_PEN0);
  }
}

void ckong::drawBigAt(const blit::Strip &strip, int16_t x, int16_t y) const {
  if (y >= strip.top + blit::LINES || y + BIG_SIZE <= strip.top) {
    return;
  }

  const unsigned short *colors = ckong_colormap[BIG_COLORS + (video.bigCtrl[1] & 7)];
  for (uint8_t row = 0; row < BIG_TILES; row++) {
    const int16_t top = y + TILE * row;
    if (top >= strip.top + blit::LINES || top + TILE <= strip.top) {
      continue;
    }

    // tiles: 16 a native row, native x = panel rows, native y right to left
    const uint8_t nx = big.flip & FLIP_ROWS ? BIG_TILES - 1 - row : row;
    for (uint8_t col = 0; col < BIG_TILES; col++) {
      const uint8_t ny = big.flip & FLIP_PIXELS ? col : BIG_TILES - 1 - col;
      const blit::Cells<uint16_t> tile = {
          ckong_big_tiles.data()[video.big[ny * BIG_TILES + nx]], TILE, TILE};
      blit::draw(strip, tile, x + TILE * col, top, big.flip, colors, blit::SKIP_PEN0);
    }
  }
}

void ckong::drawBig(const blit::Strip &strip) const {
  drawBigAt(strip, big.x, big.y);
  drawBigAt(strip, big.x - BIG_WRAP, big.y);
  drawBigAt(strip, big.x, big.y + BIG_WRAP);
  drawBigAt(strip, big.x - BIG_WRAP, big.y + BIG_WRAP);
}

void ckong::render_row(short row) {
  if (row < FIRST_ROW || row >= END_ROW) {
    return;
  }

  const blit::Strip strip = {frame_buffer, STRIP_W, 8 * row};
  drawTiles(strip, row);
  if (big.behind) {
    drawBig(strip);
    drawSprites(strip);
  } else {
    drawSprites(strip);
    drawBig(strip);
  }
}

const Logo &ckong::logo() {
  return ckong_logo;
}

#ifdef LED_PIN
static constexpr CRGB LOGO_RED = CRGB(0xf80000), LOGO_BLUE = CRGB(0x0030c8);

// a red barrel rolls over blue
void ckong::gameLeds(CRGB *leds) {
  static constexpr LedDotFx DOT = {8, LedPath::BOUNCE, LOGO_RED, LED_BLACK,
                                   {LOGO_BLUE, LOGO_BLUE, LOGO_BLUE, LOGO_BLUE,
                                    LOGO_BLUE, LOGO_BLUE, LOGO_BLUE}};
  ledDot(leds, led_state, DOT);
}

const CRGB ckong::MENU_LEDS[NUM_LEDS] = {LOGO_BLUE, LOGO_BLUE, LOGO_RED, LOGO_RED,
                                         LOGO_RED, LOGO_BLUE, LOGO_BLUE};
#endif

#endif  // GAME_CKONG
