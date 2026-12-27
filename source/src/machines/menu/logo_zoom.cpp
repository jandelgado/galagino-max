#include "logo_zoom.h"
#include <string.h>

namespace logo_zoom {

static constexpr int ROWS = Logo::HEIGHT;
static constexpr int ROW_BYTES = Logo::WIDTH / 2;

Place place(Layout layout, int y, int scrolled) {
  const int small = layout.small;
  const int moved = scrolled * small / (int)Logo::HEIGHT;
  const int top0 = (layout.screen - layout.large()) / 2 - moved;
  const int top1 = top0 + layout.large() - moved;
  const int end1 = top1 + small + moved;

  if (y < top0) {
    const int up = top0 - 1 - y;
    return Place{-1 - up / small, small - 1 - up % small, small};
  }
  if (y < top1) {
    return Place{0, y - top0, layout.large() - moved};
  }
  if (y < end1) {
    return Place{1, y - top1, small + moved};
  }
  return Place{2 + (y - end1) / small, (y - end1) % small, small};
}

// pixel 0 in the top nibble
static inline uint32_t load8(const uint8_t *pixels) {
  uint32_t nibbles;
  memcpy(&nibbles, pixels, sizeof(nibbles));
  return __builtin_bswap32(nibbles);
}

static inline bool isFlat(uint32_t nibbles, uint32_t color) {
  return nibbles == color * 0x11111111u;
}

// 2 * n pixels of one color
static inline void fill(uint16_t *out, uint16_t color, int n) {
  const uint32_t pair = color | (uint32_t)color << 16;
  for (int i = 0; i < n; i++, out += 2) {
    memcpy(out, &pair, sizeof(pair));
  }
}

void stretch(const uint8_t *pixels, const uint16_t *colors, int row, int width, uint16_t *out) {
  pixels += row * ROW_BYTES;
  if (width == (int)Logo::WIDTH) {
    for (int x = 0; x < width; x += 8, out += 8, pixels += 4) {
      uint32_t nibbles = load8(pixels);
      if (isFlat(nibbles, nibbles >> 28)) {
        fill(out, colors[nibbles >> 28], 4);
        continue;
      }
      for (int k = 0; k < 8; k++, nibbles <<= 4) {
        out[k] = colors[nibbles >> 28];
      }
    }
    return;
  }

  // 16.16 source step, sampled at pixel centres
  const uint32_t step = (Logo::WIDTH << 16) / width;
  uint32_t sx = step / 2;
  for (int x = 0; x < width; x++, sx += step) {
    out[x] = colors[Logo::colorIndex(pixels, sx >> 16)];
  }
}

static inline uint16_t swap(uint32_t c) {
  return (uint16_t)(c << 8 | c >> 8);
}

// Sums of four colors: R, B and G apart, g at bit 21, r at 11, b at 0
static constexpr uint32_t FIELDS = 0x07e0f81f;
static constexpr uint32_t HALF = 2u << 21 | 2u << 11 | 2u;

static inline uint32_t spreadColor(uint32_t rgb) {
  return (rgb | rgb << 16) & FIELDS;
}

// rounded quarter of a sum that includes HALF
static inline uint16_t average(uint32_t sum) {
  sum = sum >> 2 & FIELDS;
  return swap((sum | sum >> 16) & 0xffff);
}

void shrink(const uint8_t *pixels, const uint16_t *colors, int y, int height, uint16_t *out) {
  uint32_t spread[Logo::COLORS];
  for (uint32_t c = 0; c < Logo::COLORS; c++) {
    spread[c] = spreadColor(swap(colors[c]));
  }

  // samples at 1/4 and 3/4 of the output pixel, both ways
  const uint8_t *upper = pixels + (4 * y + 1) * (int)Logo::HEIGHT / (4 * height) * ROW_BYTES;
  const uint8_t *lower = pixels + (4 * y + 3) * (int)Logo::HEIGHT / (4 * height) * ROW_BYTES;
  const int pixelsOut = width(height);

  if (pixelsOut == ROW_BYTES) {
    // half size: a source byte per output pixel
    for (int x = 0; x < ROW_BYTES; x++) {
      const uint32_t a = upper[x];
      const uint32_t b = lower[x];
      out[x] = average(spread[a >> 4] + spread[a & 15] + spread[b >> 4] + spread[b & 15] + HALF);
    }
    return;
  }

  // 8.24, rounded up: a sample on a pixel boundary must not fall short of it
  const uint32_t step = ((Logo::WIDTH << 24) + pixelsOut - 1) / pixelsOut;
  uint32_t sx = (step + 3) / 4;
  for (int x = 0; x < pixelsOut; x++, sx += step) {
    const uint32_t left = sx >> 24;
    const uint32_t right = (sx + (step + 1) / 2) >> 24;
    out[x] = average(spread[Logo::colorIndex(upper, left)] + spread[Logo::colorIndex(upper, right)] +
                     spread[Logo::colorIndex(lower, left)] + spread[Logo::colorIndex(lower, right)] + HALF);
  }
}

void Smoother::setColors(const uint16_t *colors) {
  if (memcmp(current, colors, sizeof(current)) == 0) {
    return;
  }
  memcpy(current, colors, sizeof(current));

  uint32_t spread[Logo::COLORS];
  int luma[Logo::COLORS];
  for (uint32_t c = 0; c < Logo::COLORS; c++) {
    const uint32_t rgb = swap(colors[c]);
    spread[c] = spreadColor(rgb);
    luma[c] = (77 * (rgb >> 11 << 1) + 150 * (rgb >> 5 & 63) + 29 * ((rgb & 31) << 1)) >> 8;
  }

  for (uint32_t p = 0; p < Logo::COLORS; p++) {
    for (uint32_t q = 0; q < Logo::COLORS; q++) {
      const int d = luma[p] - luma[q];
      distances[p << 4 | q] = d < 0 ? -d : d;
      const uint32_t diagonal = spread[p] + spread[q] + HALF;
      uint16_t *blend = blends[p << 4 | q];
      for (uint32_t own = 0; own < Logo::COLORS; own++) {
        blend[own] = average(diagonal + 2 * spread[own]);
      }
    }
  }
}

void Smoother::rows(const uint8_t *pixels, int row, uint16_t *upper, uint16_t *lower) const {
  const uint8_t *above = pixels + (row < 0 ? 0 : row) * ROW_BYTES;
  const uint8_t *below = pixels + (row + 1 < ROWS ? row + 1 : ROWS - 1) * ROW_BYTES;

  // A step works on source columns i - 1 (a over c) and i (b over d), between
  // them lie output columns 2i - 1 and 2i. Column -1 is no pixel of the logo.
  const uint16_t upperBefore = upper[-1];
  const uint16_t lowerBefore = lower[-1];
  uint16_t *up = upper - 1;
  uint16_t *low = lower - 1;
  uint32_t a = above[0] >> 4;
  uint32_t c = below[0] >> 4;
  for (uint32_t i = 0; i < Logo::WIDTH; i += 8, up += 16, low += 16) {
    uint32_t aboveNibbles = load8(above + i / 2);
    uint32_t belowNibbles = load8(below + i / 2);

    // 70 % of the pixels
    if (a == c && aboveNibbles == belowNibbles && isFlat(aboveNibbles, a)) {
      fill(up, current[a], 8);
      fill(low, current[a], 8);
      continue;
    }

    for (int k = 0; k < 16; k += 2, aboveNibbles <<= 4, belowNibbles <<= 4) {
      const uint32_t b = aboveNibbles >> 28;
      const uint32_t d = belowNibbles >> 28;
      const uint32_t rising = b << 4 | c;
      const uint32_t falling = a << 4 | d;
      const uint16_t *blend = blends[distances[rising] <= distances[falling] ? rising : falling];
      up[k] = blend[a];
      up[k + 1] = blend[b];
      low[k] = blend[c];
      low[k + 1] = blend[d];
      a = b;
      c = d;
    }
  }
  // right edge: no column beyond the last
  const uint16_t *blend = blends[a << 4 | c];
  *up = blend[a];
  *low = blend[c];
  upper[-1] = upperBefore;
  lower[-1] = lowerBefore;
}

} // namespace logo_zoom
