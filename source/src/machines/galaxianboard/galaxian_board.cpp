#include "../../catalog.h"
#if defined(GAME_GALAXIAN) || defined(GAME_MOONCRESTA) || defined(GAME_SCRAMBLE) || \
    defined(GAME_SUPERCOBRA) || defined(GAME_TURTLES) || defined(GAME_AMIDAR) ||   \
    defined(GAME_FROGGER) || defined(GAME_ANTEATER) || defined(GAME_JUMPBUG)

#include "galaxian_board.h"

// render strip width (renderWidth())
static const int16_t GALAXIAN_BOARD_STRIP_W = 224;
static const uint8_t TILE_COLS = 28;
static const uint8_t SPRITE_SIZE = 16;
// MAME sprites_draw: the line buffer drops native x < 16 + 1, panel lines < 33
static const int16_t SPRITE_TOP = 33;

static const unsigned short BULLET_WHITE = 0xffff;
static const unsigned short BULLET_YELLOW = 0xe0ff;  // byte-swapped RGB565
static const uint8_t MISSILE = 7;                    // the player's bullet
static const uint8_t SHELL_LINES = 4;
static const uint8_t DOT_LINES = 2;

const uint8_t galaxianBoard::COLOR_DIRECT[8] = {0, 1, 2, 3, 4, 5, 6, 7};

blit::Strip galaxianBoard::rowStrip(short row) const {
  return {frame_buffer, GALAXIAN_BOARD_STRIP_W, (int16_t)(8 * row)};
}

void galaxianBoard::scanSprites(const uint8_t *ram) {
  active_sprites = 0;

  // base[0]=Y  base[1]=code|flipx|flipy  base[2]=color  base[3]=X
  for (int idx = 7; idx >= 0; idx--) {
    const uint8_t *base = ram + 4 * idx;

    struct sprite_S spr;
    spr.code = base[1] & 0x3f;
    spr.flags = (base[1] >> 6) & 3;
    spr.color = base[2] & 7;

    // MAME sprites_draw, ROT90 over the visible lines 16-239: sy = 240 -
    // base[0] (sprites 0-2 one line earlier) is column base[0] - 16, sx =
    // base[3] + 1 is line base[3] + 17
    spr.x = base[0] - 16 - (idx < 3);
    spr.y = base[3] + 17;

    if (base[3] && (spr.y > -16) && (spr.y < 288) && (spr.x > -16) && (spr.x < 224)) {
      sprite[active_sprites++] = spr;
    }
  }
}

void galaxianBoard::scanBullets(const uint8_t *ram, int16_t yBase) {
  // MAME bullets_draw: bullet b is on scanline 255 - base[1] (bullets 0-2
  // one later), 90° rotation: the scanline is the panel column (same
  // direction as the tile scroll); base[3] is the line. A scanline shows one
  // shell (the last match) and the missile.
  bullet_active = 0;
  for (uint8_t b = 0; b < BULLETS; b++) {
    const uint8_t *base = ram + 4 * b;
    bullet_x[b] = base[1] - 16 - (b < 3);
    bullet_y[b] = yBase - base[3];
    if (bullet_x[b] < 0 || bullet_x[b] >= 224) {
      continue;
    }
    if (b != MISSILE) {
      for (uint8_t s = 0; s < b; s++) {
        if (bullet_x[s] == bullet_x[b]) {
          bullet_active &= ~(1 << s);
        }
      }
    }
    bullet_active |= 1 << b;
  }
}

uint8_t galaxianBoard::rowScroll(short row) const {
  if (board.scroll == SCROLL_NONE) {
    return 0;
  }

  // even attribute bytes, one per row (a column in MAME's landscape)
  const uint8_t s = board.attr[2 * (row - 2)];
  return board.scroll == SCROLL_NIBBLES ? (uint8_t)((s << 4) | (s >> 4)) : s;
}

void galaxianBoard::drawTile(const blit::Strip &strip, uint16_t addr, int x) {
  uint16_t code = board.vram[addr];
  if (tileBank && (code & 0xc0) == 0x80) {
    code = (code & 0x3f) | tileBank;
  }

  const blit::Cells<uint16_t> tile = {board.tiles[code], 8, 8};
  const unsigned short *colors = board.colors[board.tileColor[board.attr[2 * (addr & 31) + 1] & 7]];
  blit::draw(strip, tile, x, strip.top, FLIP_NONE, colors, blit::SKIP_PEN0);
}

void galaxianBoard::drawTiles(short row) {
  const blit::Strip strip = rowStrip(row);
  const uint8_t scroll = rowScroll(row);

  // the row moves right by scroll pixels: scroll / 8 tiles further in video
  // RAM (32 bytes a tile), the rest in pixels. Column -1 is the tile entering
  // at the left edge; the strip clips both edges.
  const uint16_t shift = (scroll & ~7) << 2;
  const uint8_t sub = scroll & 7;
  for (int col = sub ? -1 : 0; col < TILE_COLS; col++) {
    const uint16_t first = col >= 0 ? tileaddr[row][col] : tileaddr[row][0] + 32;
    drawTile(strip, (first + shift) & 1023, 8 * col + sub);
  }
}

void galaxianBoard::drawSprites(short row) {
  const blit::Strip strip = rowStrip(row);
  const int16_t bottom = strip.top + blit::LINES;
  const int16_t top = strip.top > SPRITE_TOP ? strip.top : SPRITE_TOP;
  if (top >= bottom) {
    return;
  }

  for (uint8_t s = 0; s < active_sprites; s++) {
    const sprite_S &spr = sprite[s];
    if (spr.y >= bottom || spr.y + SPRITE_SIZE <= top) {
      continue;
    }

    const blit::Cells<uint16_t> cells = {(const uint16_t *)board.sprites[spr.code], SPRITE_SIZE,
                                         SPRITE_SIZE};
    const unsigned short *colors = board.colors[spr.color];
    if (top == strip.top) {
      blit::draw(strip, cells, spr.x, spr.y, spr.flags & 3, colors, blit::SKIP_PEN0);
      continue;
    }

    // the strip with the clip line: only the sprite rows from it on
    const int16_t from = spr.y > top ? spr.y : top;
    const int16_t to = spr.y + SPRITE_SIZE < bottom ? spr.y + SPRITE_SIZE : bottom;
    blit::rows(strip, cells, spr.x, from - strip.top, from - spr.y, to - from, spr.flags & 3,
               colors, blit::SKIP_PEN0);
  }
}

void galaxianBoard::drawBullets(short row, BulletStyle style) {
  if (!bullet_active) {
    return;
  }

  const blit::Strip strip = rowStrip(row);
  const int16_t width = strip.width;
  const uint8_t lines = style == SHELLS ? SHELL_LINES : DOT_LINES;

  for (uint8_t b = 0; b < BULLETS; b++) {
    if (!(bullet_active & (1 << b))) {
      continue;
    }

    const unsigned short color = style == SHELLS && b != MISSILE ? BULLET_WHITE : BULLET_YELLOW;
    for (uint8_t line = 0; line < lines; line++) {
      const int16_t y = bullet_y[b] + line - strip.top;
      if (y >= 0 && y < blit::LINES) {
        strip.pixels[y * width + bullet_x[b]] = color;
      }
    }
  }
}

#endif
