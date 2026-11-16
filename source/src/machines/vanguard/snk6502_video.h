#ifndef SNK6502_VIDEO_H
#define SNK6502_VIDEO_H

#include <stdint.h>

#include "../../emulation/blit.h"

// SNK 6502 video (MAME snk/snk6502_v.cpp: Vanguard, Fantasy, Nibbler): a
// 32 x 32 bg of ROM tiles, scrolled, opaque with pen 0 as the back color,
// and a fixed fg of CPU-written chars over it, pen 0 clear. 8 x 8 2bpp
// cells, ROT90 onto the panel, 224 columns:
//   native x (0..255) -> panel line x + 16 (flipped: 255 - x + 16)
//   native y (0..223) -> panel column 223 - y (flipped: y)
//
// Cells as the panel shows them unflipped: row r = native column r, pixel
// k = native row 7 - k.
namespace snk6502Video {

static const int WIDTH = 224;

// One frame's state. Tile RAM: fg codes, bg codes, colors, 32 x 32 each
// (index row * 32 + column, native).
struct Screen {
  const uint16_t (*bg)[8];  // bg tile cells, char bank applied
  const uint16_t (*fg)[8];  // fg char cells
  const uint8_t *fg_ram, *bg_ram, *color_ram;
  const uint16_t *palette;  // 64: fg 0-31, bg 32-63
  uint8_t scroll_x, scroll_y, backcolor;
  bool flip;
};

// Draws panel row `row` (strips 2..33 show native x 0..255).
void draw(uint16_t *frame_buffer, short row, const Screen &s);

// Sets native row y (0..7), bit plane `plane` of a cell from a gfx byte
// (bit 7 = native column 0); plane 0 is pen bit 0.
void setRow(uint16_t cell[8], int y, int plane, uint8_t value);

}  // namespace snk6502Video

#endif
