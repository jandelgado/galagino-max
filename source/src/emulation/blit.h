#ifndef BLIT_H
#define BLIT_H

#include <stdint.h>

#include "spriteflip.h"

// One drawing code for every fixed size tile and sprite, all games. Graphics
// are "cells" (romconv): one word = 8 pixels of a row, pixel 0 (leftmost on
// the panel) in the lowest bits; uint16_t at 2bpp, uint32_t at 3 and 4bpp (a
// nibble per pixel). A w x h element is h rows of w / 8 words, top row first.
//
//   panel line                       element at (x, y), 16 x 16
//   top     +----------------------+    +--+--+
//           | Strip: width x 8     |    |w0|w1|  row 0: words 0, 1
//   top + 8 +----------------------+    |w2|w3|  row 1: words 2, 3
//                                       ...
namespace blit {

// The strip render_row() fills: frame_buffer, width x 8 lines. Drawing
// is clipped to columns [left, right), the whole width unless narrowed
// (tp84: a sprite version shows only in its band of columns).
struct Strip {
  uint16_t *pixels;  // RGB565 in the display's byte order
  int16_t width;     // renderWidth(): 224, 240, 256 (DVI)
  int16_t top;       // panel line of strip line 0: 8 * row
  int16_t left, right;

  Strip(uint16_t *p, int w, int t)
      : pixels(p), width((int16_t)w), top((int16_t)t), left(0), right((int16_t)w) {}
};

static const uint8_t LINES = 8;

// One element of w x h pixels (multiples of 8).
template <typename Word> struct Cells {
  const Word *cells;
  uint8_t w, h;
};

// Pens drawn: bit p set = pen p is drawn. Opaque element (background
// tiles): ALL; pen 0 transparent: SKIP_PEN0.
static const uint16_t ALL = 0xffff;
static const uint16_t SKIP_PEN0 = 0xfffe;

// One overload per word type (2bpp, 3 / 4bpp), each a copy in IRAM.

// Draws the part of an element at panel (x, y) that falls into the strip,
// clipped on all four edges. flip: SpriteFlip bits.
void draw(const Strip &s, const Cells<uint16_t> &e, int x, int y, uint8_t flip,
          const uint16_t *pal, uint16_t opaque);
void draw(const Strip &s, const Cells<uint32_t> &e, int x, int y, uint8_t flip,
          const uint16_t *pal, uint16_t opaque);

// Rows [first, first + n) of an element (after flip) to strip lines
// [line, line + n), x as in draw(). For line renderers that pick rows
// themselves.
void rows(const Strip &s, const Cells<uint16_t> &e, int x, uint8_t line, uint8_t first,
          uint8_t n, uint8_t flip, const uint16_t *pal, uint16_t opaque);
void rows(const Strip &s, const Cells<uint32_t> &e, int x, uint8_t line, uint8_t first,
          uint8_t n, uint8_t flip, const uint16_t *pal, uint16_t opaque);

// Pixels [k, k + n) of one word to strip line `line`, pixel k at x: a
// scrolling tile row that starts or ends inside a tile. Clipped as draw().
void span(const Strip &s, uint16_t cell, int x, uint8_t line, uint8_t k, uint8_t n,
          const uint16_t *pal, uint16_t opaque);
void span(const Strip &s, uint32_t cell, int x, uint8_t line, uint8_t k, uint8_t n,
          const uint16_t *pal, uint16_t opaque);

// Opaque mask of the pens whose color is not 0 (black = transparent, as the
// pacman / Namco sprite loops `if (col)`), for `pens` pens of pal.
uint16_t opaqueByColor(const uint16_t *pal, uint8_t pens);

}  // namespace blit

#endif
