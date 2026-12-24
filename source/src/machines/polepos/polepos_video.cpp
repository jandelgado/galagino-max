#include "../../catalog.h"
#if defined(GAME_POLEPOS) || defined(GAME_POLEPOS2)

#include "polepos_video.h"

#include "../../emulation/blit.h"

namespace polepos_video {

static const int BG_ROWS = 16;              // tilemap 64 x 16, scanned by columns
static const int BG_WIDTH_MASK = 0x1ff;
static const int ALPHA_COLS = 32;
static const int ALPHA_128V_ROW = 16;
static const int CHAR_PENS = 4;
static const int SPRITE_PENS = 16;
static const int ALPHA_HALF = 256;          // alphaColors entries per 128V half
static const int SPRITE_HALF = 1024;
static const int OPAQUE_SPRITES = 64;       // sprite masks follow the alpha ones
static const int ROAD_VALUES = 64;
static const int ROAD_BITS1 = 0x2000, ROAD_BITS2 = 0x4000;
static const int ROAD_CHUNKS = NATIVE_WIDTH / 8 + 1;
static const uint16_t ROAD_OFF = 0x200;     // road ROMs disabled: pen 0
static const int X_WRAP = 0x3ff, Y_WRAP = 0x1ff;
static const int ZOOM_BITS = 6, ZOOM_MASK = 0x3f;
static const uint32_t BLANK_ROW[4] = {};    // sprite code without a ROM: pen 0
static const int SCALE_ROW = 64;

// gear box: alpha chars and colours of the HUD's "LAP" (green) and "TOP" (pink)
static const uint8_t GEAR_CHAR[] = {0, 0x15, 0x11};   // -, L, H (font: A = 0x0a)
static const uint8_t GEAR_COLOR[] = {0, 0x04, 0x05};
static const int GEAR_PAD = (GEAR_BOX - 8) / 2;
static const uint16_t BLACK = 0;

// output column of native x
static inline void put(uint16_t *dst, int x, uint16_t c) {
  const int col = x - CROP_LEFT;
  if (col >= 0 && col < OUT_WIDTH) {
    dst[col] = c;
  }
}

// MAME draw_sprites: attributes per sprite, 128V by the first line
void Renderer::prepare(const VideoState &v) {
  for (int i = 0; i < SPRITES; i++) {
    const uint16_t *pos = v.spritePos + 2 * i;
    const uint16_t *siz = v.spriteSize + 2 * i;
    Sprite &s = list[i];

    s.sx = (int16_t)((pos[1] & X_WRAP) - 0x40 + 4);
    s.sy = (int16_t)(512 - (pos[0] & Y_WRAP) + 1);   // buffered: one line late
    s.sizex = (siz[1] >> 8) & ZOOM_MASK;
    s.sizey = (siz[0] >> 8) & ZOOM_MASK;
    s.big = siz[0] & 0x8000;

    const uint8_t code = siz[0] & 0x7f;
    const bool flip = siz[0] & 0x80;
    s.flip = flip ? (s.big ? 0x1f : 0x0f) : 0;
    if (s.big) {
      s.cells = code < roms.sprites32Count ? roms.sprites32[code] : nullptr;
    } else {
      s.cells = roms.sprites16[code];
    }

    const uint8_t color = siz[1] & 0x3f;
    const int half = s.sy >= LINE_128V;
    s.colors = roms.spriteColors + half * SPRITE_HALF + color * SPRITE_PENS;
    s.opaque = roms.opaque[OPAQUE_SPRITES + color];
  }
}

// tilemap x = screen x + hscroll
void Renderer::background(uint16_t *dst, int line, uint16_t hscroll, const uint16_t *viewRam) const {
  const int row = line >> 3, fy = line & 7;
  for (int x = CROP_LEFT; x < CROP_LEFT + OUT_WIDTH;) {
    const int tx = (x + hscroll) & BG_WIDTH_MASK;
    const uint16_t tile = viewRam[(tx >> 3) * BG_ROWS + row];
    const uint16_t cell = roms.bg[charCode(tile) & roms.charMask][fy];
    const uint16_t *pal = roms.bgColors + ((tile >> 8) & 0x3f) * CHAR_PENS;

    for (int k = tx & 7; k < 8 && x < CROP_LEFT + OUT_WIDTH; k++, x++) {
      dst[x - CROP_LEFT] = pal[cell >> (2 * k) & 3];
    }
  }
}

// MAME draw_road: 8 pixel chunks, each a start value from the control ROM
// plus a step per pixel from the two bit ROMs
void Renderer::road(uint16_t *dst, int line, const VideoState &v) const {
  const int yoffs = ((roms.vpos[line] + v.roadVscroll) >> 3) & (ROAD_PALS - 1);
  const uint16_t *pal = roms.roadColors + v.roadPal[yoffs] * ROAD_VALUES;
  int xoffs = v.roadX[line & (ROAD_LINES - 1)];
  const int xscroll = xoffs & 7;
  xoffs &= ~7;

  for (int k = 0; k < ROAD_CHUNKS; k++, xoffs += 8) {
    const int x0 = k * 8 - xscroll;
    if (x0 + 8 <= CROP_LEFT || x0 >= CROP_LEFT + OUT_WIDTH) {
      continue;
    }
    if (xoffs & ROAD_OFF) {
      for (int i = 0; i < 8; i++) {
        put(dst, x0 + i, pal[0]);
      }
      continue;
    }

    const int romoffs = ((line & (ROAD_LINES - 1)) << 6) + ((xoffs & 0x1f8) >> 3);
    const uint8_t control = roms.road[romoffs];
    const uint8_t bits1 = roms.road[ROAD_BITS1 + romoffs];
    const uint8_t bits2 = roms.road[ROAD_BITS2 + ((romoffs & 0xfff) | ((romoffs & 0x1000) >> 1))];
    int roadval = control & 0x3f;
    const bool carin = control >> 7;

    // MAME takes bits 8..1 (bit 8 of a byte is 0)
    for (int i = 0; i < 8; i++) {
      const int b = 8 - i;
      int bits = ((bits1 >> b) & 1) + (((bits2 >> b) & 1) << 1);
      if (!carin && bits) {
        bits++;
      }
      put(dst, x0 + i, pal[roadval & 0x3f]);
      roadval += bits;
    }
  }
}

// MAME zoom_sprite, one line: each source pixel is offered twice, the zoom
// counter advances the screen x on its carry. Transparent pixels and words
// only advance it.
void Renderer::sprites(uint16_t *dst, int line) const {
  static const int WORD_PIXELS = 8;

  for (const Sprite &s : list) {
    const int y = (line - s.sy) & Y_WRAP;
    if (y > s.sizey) {
      continue;
    }

    int dy = roms.scale[y * SCALE_ROW + s.sizey] & 0x1f;
    const int words = s.big ? 4 : 2;
    if (!s.big) {
      dy >>= 1;
    }
    const uint32_t *row = s.cells ? s.cells + dy * words : BLANK_ROW;
    const uint8_t flipWord = s.flip >> 3, flipPixel = s.flip & 7;
    const uint32_t opaque = s.opaque, step = 1 + s.sizex;
    const bool blankOpaque = opaque & 1;

    uint32_t x = (uint32_t)(s.sx & X_WRAP) << ZOOM_BITS;   // zoom counter in the low bits
    for (int w = 0; w < words; w++) {
      const uint32_t pens = row[w ^ flipWord];
      if (!pens && !blankOpaque) {
        x += 2 * WORD_PIXELS * step;
        continue;
      }
      for (int px = 0; px < WORD_PIXELS; px++) {
        const uint8_t pen = pens >> ((px ^ flipPixel) * 4) & 15;
        if (opaque >> pen & 1) {
          const uint16_t c = s.colors[pen];
          put(dst, (x >> ZOOM_BITS) & X_WRAP, c);
          put(dst, ((x + step) >> ZOOM_BITS) & X_WRAP, c);
        }
        x += 2 * step;
      }
    }
  }
}

// MAME tx_get_tile_info: CHACL low = Z80 text, colour 0
void Renderer::alpha(uint16_t *strip, int row, bool chacl, const uint16_t *alphaRam) const {
  const int line = (row - FIRST_STRIP) * STRIP_LINES + VIS_TOP;
  const int trow = line >> 3;
  const blit::Strip s(strip, OUT_WIDTH, line);
  const uint16_t *colors = roms.alphaColors + (trow >= ALPHA_128V_ROW) * ALPHA_HALF;

  for (int col = 0; col < ALPHA_COLS; col++) {
    const uint16_t tile = alphaRam[trow * ALPHA_COLS + col];
    const uint8_t color = chacl ? (tile >> 8) & 0x3f : 0;
    const uint16_t code = chacl ? charCode(tile) & roms.charMask : tile & 0xff;
    const blit::Cells<uint16_t> e = {roms.alpha[code], 8, 8};
    blit::draw(s, e, col * 8 - CROP_LEFT, line, 0, colors + color * CHAR_PENS, roms.opaque[color]);
  }
}

// a frame in the char's colour around the char on black
void Renderer::gearBox(uint16_t *strip, int top, Gear gear) const {
  const uint16_t *cell = roms.alpha[GEAR_CHAR[gear]];
  const uint16_t *colors = roms.alphaColors + ALPHA_HALF + GEAR_COLOR[gear] * CHAR_PENS;
  const uint16_t opaque = roms.opaque[GEAR_COLOR[gear]];
  uint8_t ink = 0;
  for (int y = 0; y < 8; y++) {
    for (int k = 0; k < 8; k++) {
      ink = ink ? ink : (cell[y] >> (2 * k) & 3);
    }
  }

  for (int l = 0; l < STRIP_LINES; l++) {
    const int y = top + l - GEAR_BOX_Y;
    if (y < 0 || y >= GEAR_BOX) {
      continue;
    }
    uint16_t *dst = strip + l * OUT_WIDTH + GEAR_BOX_X - CROP_LEFT;
    const bool edge = y == 0 || y == GEAR_BOX - 1;
    const int cy = y - GEAR_PAD;
    for (int x = 0; x < GEAR_BOX; x++) {
      const int cx = x - GEAR_PAD;
      uint16_t c = BLACK;
      if (edge || x == 0 || x == GEAR_BOX - 1) {
        c = colors[ink];
      } else if (cy >= 0 && cy < 8 && cx >= 0 && cx < 8) {
        const uint8_t pen = cell[cy] >> (2 * cx) & 3;
        c = (opaque >> pen & 1) ? colors[pen] : BLACK;
      }
      dst[x] = c;
    }
  }
}

void Renderer::render(uint16_t *strip, int row, const VideoState &v, const uint16_t *alphaRam,
                      const uint16_t *viewRam) const {
  const int top = (row - FIRST_STRIP) * STRIP_LINES + VIS_TOP;
  if (row < FIRST_STRIP || top >= VIS_TOP + VIS_LINES) {
    return;
  }

  for (int l = 0; l < STRIP_LINES; l++) {
    uint16_t *dst = strip + l * OUT_WIDTH;
    const int line = top + l;
    if (line < LINE_128V) {
      background(dst, line, v.hscroll, viewRam);
    } else {
      road(dst, line, v);
    }
    sprites(dst, line);
  }
  alpha(strip, row, v.chacl, alphaRam);
  if (v.gear != GEAR_NONE) {
    gearBox(strip, top, v.gear);
  }
}

}  // namespace polepos_video

#endif  // GAME_POLEPOS || GAME_POLEPOS2
