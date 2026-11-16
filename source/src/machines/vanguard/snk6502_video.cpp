#include "../../catalog.h"
#if defined(GAME_VANGUARD) || defined(GAME_FANTASY) || defined(GAME_NIBBLER)

#include "snk6502_video.h"

namespace snk6502Video {

static const int TOP_BORDER = 16;  // 256 native columns centered in 288 lines

// bg: every tile column (native x) is a row of tiles across the panel; a
// strip crosses at most two of them, scrolled anywhere
static void drawBg(const blit::Strip &strip, const Screen &s, int sx0) {
  // pen 0 shows the back color
  uint16_t pens[8][4];
  for (int g = 0; g < 8; g++) {
    pens[g][0] = s.palette[32 + s.backcolor * 4];
    for (int p = 1; p < 4; p++) {
      pens[g][p] = s.palette[32 + g * 4 + p];
    }
  }

  const uint8_t flip = s.flip ? FLIP_ROWS | FLIP_PIXELS : FLIP_NONE;
  const int dir = s.flip ? -1 : 1;  // tile column step down the panel
  const int bx = (sx0 + s.scroll_x) & 255;
  const int by = ((s.flip ? 0 : 223) + s.scroll_y) & 255;  // native y of panel column 0
  const int x0 = -(s.flip ? by & 7 : 7 - (by & 7));

  int col = bx >> 3;
  for (int y = strip.top - (s.flip ? 7 - (bx & 7) : bx & 7); y < strip.top + blit::LINES;
       y += 8, col = (col + dir) & 31) {
    int trow = by >> 3;
    for (int x = x0; x < WIDTH; x += 8, trow = (trow - dir) & 31) {
      const int ti = trow * 32 + col;
      const blit::Cells<uint16_t> tile = {s.bg[s.bg_ram[ti]], 8, 8};
      blit::draw(strip, tile, x, y, flip, pens[(s.color_ram[ti] >> 3) & 7], blit::ALL);
    }
  }
}

// fg: fixed, tile column sx0 >> 3, 28 tiles across
static void drawFg(const blit::Strip &strip, const Screen &s, int sx0) {
  const uint8_t flip = s.flip ? FLIP_ROWS | FLIP_PIXELS : FLIP_NONE;
  const int col = sx0 >> 3;
  for (int k = 0; k < WIDTH / 8; k++) {
    const int ti = (s.flip ? k : 27 - k) * 32 + col;
    const blit::Cells<uint16_t> chr = {s.fg[s.fg_ram[ti]], 8, 8};
    blit::draw(strip, chr, 8 * k, strip.top, flip, s.palette + (s.color_ram[ti] & 7) * 4,
               blit::SKIP_PEN0);
  }
}

void draw(uint16_t *frame_buffer, short row, const Screen &s) {
  const int py0 = 8 * row - TOP_BORDER;
  if (py0 < 0 || py0 >= 256) {
    return;
  }

  const blit::Strip strip(frame_buffer, WIDTH, 8 * row);
  const int sx0 = s.flip ? 255 - py0 : py0;  // native x of strip line 0
  drawBg(strip, s, sx0);
  drawFg(strip, s, sx0);
}

void setRow(uint16_t cell[8], int y, int plane, uint8_t value) {
  const uint16_t mask = 1 << (((7 - y) << 1) | plane);  // pixel 7 - y
  for (int x = 0; x < 8; x++) {
    if ((value << x) & 0x80) {
      cell[x] |= mask;
    } else {
      cell[x] &= ~mask;
    }
  }
}

}  // namespace snk6502Video

#endif
