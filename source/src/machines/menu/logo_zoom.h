#ifndef LOGO_ZOOM_H
#define LOGO_ZOOM_H

#include <stdint.h>
#include "../../emulation/logo.h"

// Logos of the zooming menus (MENU_FOCUS, MENU_FOCUS_HALF): placement and
// scaling. Colors are byte swapped RGB565, as in the logos.
namespace logo_zoom {

// Lines of the screen and of a neighbour; the centred logo is twice as high.
struct Layout {
  int screen;
  int small;
  constexpr int large() const { return 2 * small; }
};

// Logo a screen line shows: `rel` logos below the one the scroll offset
// points at, its line `line` of `height` (small .. large).
struct Place {
  int rel;
  int line;
  int height;
};

// `scrolled`: lines (0 .. 95) scrolled from logo 0 centred to logo 1
// centred. Logo 0 shrinks as logo 1 grows, together always 3 * small lines:
//
//   scrolled 0, screen 5 * small:  -2 half, -1, [0 large], 1, 2 half
//   scrolled 0, screen 6 * small:  -2, -1, [0 large], 1, 2
//
// So -2 .. 3 cover every position.
Place place(Layout layout, int y, int scrolled);

static inline int width(int height) {
  return height * (int)Logo::WIDTH / (int)Logo::HEIGHT;
}

// source row of line `y` of a logo scaled to `height`
static inline int sourceRow(int y, int height) {
  return y * (int)Logo::HEIGHT / height;
}

// Source row `row` stretched to `width` pixels (>= Logo::WIDTH), nearest pixel.
void stretch(const uint8_t *pixels, const uint16_t *colors, int row, int width, uint16_t *out);

// Line `y` of a logo scaled down to `height` (<= Logo::HEIGHT) lines: each
// pixel is the average of 2 x 2 samples, at half size of its 4 source pixels.
void shrink(const uint8_t *pixels, const uint16_t *colors, int y, int height, uint16_t *out);

// 2x with smooth edges: each output pixel is half its source pixel, half the
// more similar diagonal of the four source pixels around it. The beam is
// faster than the arithmetic: a table holds every blend of three colors.
class Smoother {
public:
  // builds the table (~0.2 ms) if the colors changed
  void setColors(const uint16_t *colors);

  // Source rows `row` and `row` + 1 (-1 .. 95, clamped at the edges) give the
  // output lines 2 * row + 1 and 2 * row + 2. Element -1 of both lines must
  // be writable, it keeps its value.
  void rows(const uint8_t *pixels, int row, uint16_t *upper, uint16_t *lower) const;

private:
  // zeroed (Arena::create()): the table of an all black palette
  uint16_t blends[256][Logo::COLORS];  // [diagonal: color << 4 | color][own color]
  uint8_t distances[256];              // brightness, of a diagonal's colors
  uint16_t current[Logo::COLORS];
};

} // namespace logo_zoom

#endif // LOGO_ZOOM_H
