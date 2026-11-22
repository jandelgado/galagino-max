#include "../../catalog.h"
#ifdef GAME_VANVAN

#include "vanvan.h"
#include "vanvan_rom.h"
#include "vanvan_rom2.h"
#include "vanvan_tilemap.h"
#include "vanvan_spritemap.h"
#include "vanvan_cmap.h"
#include "../../emulation/blit.h"

static const int VANVAN_STRIP_W = 224;
static const uint16_t VANVAN_BG_GRAY = 0x748c;

vanvan::vanvan()
  : vanvan_rom(vanvan_rom_blob),
    vanvan_rom2(vanvan_rom2_blob),
    vanvan_sprites(vanvan_sprites_blob),
    vanvan_tilemap(vanvan_tilemap_blob) {}

void vanvan::reset() {
  machineBase::reset();
  nmi_enable = 0;
  startupFrameCount = 0;
}

// ROMs and RAM (mapRam()); I/O is left for ioRead / ioWrite
void vanvan::start(void) {
  rom_ptr = vanvan_rom.data();
  rom2_ptr = vanvan_rom2.data();
  map.mapRead(0x0000, 0x3fff, rom_ptr);
  map.mapRead(0x8000, 0x8fff, rom2_ptr);
  mapRam();
  selectCpu(0, map);

  // rule D7: no first unpack after the emulation task started
  vanvan_tilemap.data();
  vanvan_sprites.data();
}

// RAM at 0x4000, read mirror at 0xc000 (writes there are dropped). Writes
// at 0x4000 detect the boot, so they are mapped once the game has started.
void vanvan::mapRam() {
  map.unmap(0x4000, 0x4fff);
  map.mapRead(0x4000, 0x4fff, memory);
  map.mapRead(0xc000, 0xcfff, memory);
  if (game_started) {
    map.mapWrite(0x4000, 0x4fff, memory);
  }
}

unsigned char vanvan::ioRead(unsigned short Addr) {
  unsigned short a = Addr & 0x7fff;   // a15 don't-care for the RAM/IO region

  if ((a & 0xf000) == 0x5000) {
    unsigned char keymask = input->buttons_get();

    if (a == 0x5080) return VANVAN_DSW1;
    if (a == 0x50c0) return VANVAN_DSW2;

    if (a == 0x5000) {
      unsigned char retval = 0xff;
      if (keymask & BUTTON_UP)    retval &= ~0x01;
      if (keymask & BUTTON_LEFT)  retval &= ~0x02;
      if (keymask & BUTTON_RIGHT) retval &= ~0x04;
      if (keymask & BUTTON_DOWN)  retval &= ~0x08;
      if (keymask & BUTTON_FIRE)  retval &= ~0x10;
      if (keymask & BUTTON_COIN)  retval &= ~0x20;
      return retval;
    }

    if (a == 0x5040) {
      unsigned char retval = 0xff;
      if (keymask & BUTTON_START) retval &= ~0x20;
      return retval;
    }
  }
  return 0xff;
}

void vanvan::ioWrite(unsigned short Addr, unsigned char Value) {
  // 0xb800-0xb87f: known-harmless leftover write (Sanritsu dev code writes a
  // color LUT copy here; MAME itself .nopw()'s it - real hardware has ROM
  // there). Silently ignore.
  if (Addr >= 0x8000) return;

  unsigned short a = Addr & 0x7fff;

  if ((a & 0xf000) == 0x4000) {
    memory[a - 0x4000] = Value;

    if (!game_started && Value != 0 && startupFrameCount > 120) {
      game_started = 1;
      mapRam();
    }
    return;
  }

  if ((a & 0xff00) == 0x5000) {
    // 0x5060 to 0x506f writes through to ram (spriteram2)
    if ((a & 0xfff0) == 0x5060)
      memory[a - 0x4000] = Value;

    if (a == 0x5000)
      nmi_enable = Value & 1;

    return;
  }
}

void vanvan::outZ80(unsigned short Port, unsigned char Value) {
  unsigned char port = Port & 0xff;
  if (port == 0x01)      sn[0].write(Value);
  else if (port == 0x02) sn[1].write(Value);
}

void vanvan::run_frame(void) {
  for (int i = 0; i < INST_PER_FRAME; i++) {
    StepZ80(cpu); StepZ80(cpu); StepZ80(cpu); StepZ80(cpu);
  }

  if (!game_started && startupFrameCount <= 121)
    startupFrameCount++;

  if (nmi_enable)
    IntZ80(cpu, INT_NMI);
}

void vanvan::prepare_frame(void) {
  active_sprites = 0;
  for (int idx = 0; idx < 8 && active_sprites < 92; idx++) {
    unsigned char *sprite_base_ptr = memory + 2 * (7 - idx);
    struct sprite_S spr;

    spr.code = sprite_base_ptr[0x0ff0] >> 2;
    spr.color = sprite_base_ptr[0x0ff1] & 63;
    spr.flags = sprite_base_ptr[0x0ff0] & 3;

    // adjust sprite position on screen for upright screen; sprites 0-2
    // one pixel left (MAME m_xoffsethack)
    spr.x = 255 - 16 - sprite_base_ptr[0x1060] - (7 - idx < 3);
    spr.y = 16 + 256 - sprite_base_ptr[0x1061];

    if ((spr.code < 64) &&
        (spr.y > -16) && (spr.y < 288) &&
        (spr.x > -16) && (spr.x < 224)) {

      sprite[active_sprites++] = spr;

      // MAME draws every sprite a second time 256 lines up: one below
      // line 256 shows again at the top edge
      if (spr.y > 256) {
        spr.y -= 256;
        sprite[active_sprites++] = spr;
      }
    }
  }
}

// Tiles opaque, pen 0 light gray; then the 16x16 sprites (flipped at draw
// time, black pens clear) on top. Rows 0, 1, 34 and 35 are outside the visible
// area (MAME visarea: 32 of the 36 native tile rows) and stay black, tiles
// and sprites (a sprite leaving the screen must not show in the margin).
void vanvan::render_row(short row) {
  if (row < 2 || row > 33) return;

  const blit::Strip strip(frame_buffer, VANVAN_STRIP_W, 8 * row);

  // Pen 0 of the PROM is black (dark red in color blocks 10-15, MAME
  // draws it), yet the real cabinet's playfield background is a light
  // gray: pen 0 of the tiles is that gray, not the PROM color.
  uint16_t pal[4] = { VANVAN_BG_GRAY, 0, 0, 0 };
  int palColor = -1;
  for (int col = 0; col < 28; col++) {
    unsigned short addr = tileaddr[row][col];
    const int color = memory[0x400 + addr] & 63;
    if (color != palColor) {
      const unsigned short *colors = vanvan_colormap[color];
      pal[1] = colors[1];
      pal[2] = colors[2];
      pal[3] = colors[3];
      palColor = color;
    }
    const blit::Cells<uint16_t> tile = { vanvan_tilemap[memory[addr]], 8, 8 };
    blit::rows(strip, tile, 8 * col, 0, 0, blit::LINES, FLIP_NONE, pal, blit::ALL);
  }

  for (unsigned char s = 0; s < active_sprites; s++) {
    const sprite_S &spr = sprite[s];
    if (spr.y >= strip.top + blit::LINES || spr.y + 16 <= strip.top) continue;

    // uint32_t[16] rows of 16 pixels = the same bytes as 2bpp cells. A pen
    // is clear where its color is black (MAME transmask), pen 0 of color
    // blocks 10-15 is dark red and drawn.
    const blit::Cells<uint16_t> e = { (const uint16_t *)vanvan_sprites[spr.code], 16, 16 };
    const unsigned short *colors = vanvan_colormap[spr.color & 63];
    blit::draw(strip, e, spr.x, spr.y, spr.flags, colors, blit::opaqueByColor(colors, 4));
  }
}

const Logo &vanvan::logo(void) {
  return vanvan_logo;
}

#ifdef LED_PIN
void vanvan::gameLeds(CRGB *leds) {
  static constexpr LedDotFx DOT = {5, LedPath::BOUNCE, LED_WHITE, LED_BLACK,
                                   {LED_RED, LED_RED, LED_RED, LED_RED, LED_RED, LED_RED, LED_RED}};
  ledDot(leds, led_state, DOT);
}

const CRGB vanvan::MENU_LEDS[NUM_LEDS] = {LED_RED, LED_YELLOW, LED_RED, LED_WHITE, LED_RED, LED_YELLOW, LED_RED};
#endif

#endif // GAME_VANVAN
