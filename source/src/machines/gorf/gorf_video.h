#ifndef GORF_VIDEO_H
#define GORF_VIDEO_H

#include <math.h>
#include <stdint.h>

// Pure Gorf render model (host tested): palette, 320 -> 288 row map, one
// output row from the 2bpp bitmap (MAME screen_update_astrocde, ROT270).
//
// Player view: column c = MAME line c (0..239), row = game row g (0 = top).
// Game pixel p (0..319, MAME x - 16) = 319 - g; byte p >> 2, bits 7-6 first.
// effy = c - TOP, active when 0 <= effy < vblank, else bgdata.
namespace gorf_video {

constexpr int OUT_W = 240, OUT_H = 288, GAME_ROWS = 320, BYTES = 80, LINES = 204, TOP = 22;
constexpr int GROUP = 10;  // game rows per merge group; GROUP - 1 output rows

// MAME astrocade_palette: 32 hues x 16 luma, index = color byte << 1 (luma
// = (byte & 7) << 1; odd luma only reached through sparkle). RGB565, bytes
// swapped for SPI.
inline void buildPalette(uint16_t pal[512]) {
  for (int color = 0; color < 32; color++) {
    const double angle = (color / 32.0) * (2.0 * M_PI);
    const float ry = color ? (float)(0.75 * sin(angle)) : 0;
    const float by = color ? (float)(1.15 * cos(angle)) : 0;
    for (int luma = 0; luma < 16; luma++) {
      const float y = luma / 15.0f;
      int c[3] = {(int)((ry + y) * 255),
                  (int)(((y - 0.299f * (ry + y) - 0.114f * (by + y)) / 0.587f) * 255),
                  (int)((by + y) * 255)};
      for (int i = 0; i < 3; i++) c[i] = c[i] < 0 ? 0 : (c[i] > 255 ? 255 : c[i]);
      const uint16_t v = (uint16_t)(((c[0] & 0xf8) << 8) | ((c[1] & 0xfc) << 3) | (c[2] >> 3));
      pal[color * 16 + luma] = (uint16_t)((v << 8) | (v >> 8));
    }
  }
}

// src[r] = game row (0 = top of player view), merge[r] = 1: also try row src[r] + 1.
// 10 game rows -> 9 output rows (the 9th reads rows 8 and 9): 32 merges.
inline void buildRowMap(uint16_t src[OUT_H], uint8_t merge[OUT_H]) {
  for (int r = 0; r < OUT_H; r++) {
    const int k = r / (GROUP - 1), i = r % (GROUP - 1);
    src[r] = (uint16_t)(k * GROUP + i);
    merge[r] = (i == GROUP - 2);
  }
}

struct Regs {
  uint8_t colors[8];  // ports 0-7; 0-3 right of the split, 4-7 left of it
  uint8_t split;      // colorsplit: 2 * (d & 0x3f), in bytes (4 px) from MAME x 16
  uint8_t bg;         // bgdata: ((d >> 6) & 3) * 0x55
  uint8_t vblank;     // game lines
  uint8_t sparkle[4]; // outlatch q2-q5; 0 = pixel value twinkles
};

// Replaces the luma of a color byte with a pseudo-random 4-bit value (MAME
// uses a 17-bit LFSR array per pixel position; this is a position + frame hash).
inline uint16_t sparkleColor(const uint16_t *pal, uint8_t colorByte, int col, int gameRow,
                             uint32_t frame) {
  const uint32_t h = ((uint32_t)(col * 7 + gameRow * 13) + frame * 29) * 0x9E3779B1u;
  return pal[((colorByte << 1) & 0x1f0) | (h >> 28)];
}

// Per pixel code of renderRow(): -Os keeps a plain inline function (or a
// lambda) as a call per pixel, in flash.
#define GORF_INLINE static inline __attribute__((always_inline))

// One game row as renderRow() reads it: byte and bit position inside a
// bitmap line, panel color per pixel value (left or right of the split).
struct RowSource {
  int byte, shift;
  const uint8_t *colors;
  uint16_t lut[4];
};

GORF_INLINE RowSource rowSource(const Regs &r, const uint16_t *pal, int gameRow) {
  const int p = GAME_ROWS - 1 - gameRow;
  RowSource s;
  s.byte = p >> 2;
  s.shift = 6 - 2 * (p & 3);
  s.colors = &r.colors[s.byte < r.split ? 4 : 0];

  // sparkle on pixel 0 is black (stars come later)
  s.lut[0] = r.sparkle[0] ? pal[s.colors[0] << 1] : pal[0];
  for (int i = 1; i < 4; i++) {
    s.lut[i] = pal[s.colors[i] << 1];
  }
  return s;
}

// Row state of renderRow(). b: second game row of a merged pair, else null.
// twinkle bit n: pixel value n (1..3) sparkles, no fixed color.
struct RowPair {
  RowSource a;
  const RowSource *b;
  uint8_t twinkle;
  int gameRow;
};

// Color of column c; da, db: bitmap bytes holding the pixel of a, b.
GORF_INLINE uint16_t rowPixel(const RowPair &row, const RowSource *b, uint8_t da, uint8_t db,
                              const uint16_t *pal, uint32_t frame, int c) {
  const RowSource *s = &row.a;
  int pix = (da >> s->shift) & 3;
  if (pix == 0 && b) {
    pix = (db >> b->shift) & 3;
    s = pix ? b : s;
  }

  if ((row.twinkle >> pix) & 1) {
    return sparkleColor(pal, s->colors[pix], c, row.gameRow, frame);
  }
  return s->lut[pix];
}

// One output row, columns 0..239. gameRow2 >= 0 (merged pair): where gameRow
// has pixel value 0, gameRow2's pixel and colors are taken. Sparkle pixels with
// value 0 are black; stars are drawn on top by the machine (see buildStars,
// sparkleColor).
//
//   column 0 .. TOP-1 | TOP .. TOP+lines-1 | .. 239
//   bgdata            | bitmap line c-TOP  | bgdata
GORF_INLINE void renderRow(const uint8_t *vram, const Regs &r, int gameRow, int gameRow2,
                           const uint16_t *pal, uint32_t frame, uint16_t *dst) {
  const int lines = r.vblank < LINES ? r.vblank : LINES;
  const int end = TOP + lines;
  RowSource second;
  RowPair row = {rowSource(r, pal, gameRow), nullptr, 0, gameRow};
  if (gameRow2 >= 0) {
    second = rowSource(r, pal, gameRow2);
    row.b = &second;
  }
  for (int i = 1; i < 4; i++) {
    row.twinkle |= (r.sparkle[i] == 0) << i;
  }

  int c = 0;
  for (; c < TOP; c++) {
    dst[c] = rowPixel(row, row.b, r.bg, r.bg, pal, frame, c);
  }

  // 8 of 9 rows are single: their loop has no second row to test
  const uint8_t *line = vram + row.a.byte;
  if (row.b) {
    const int toB = second.byte - row.a.byte;
    for (; c < end; c++, line += BYTES) {
      dst[c] = rowPixel(row, row.b, line[0], line[toB], pal, frame, c);
    }
  } else {
    for (; c < end; c++, line += BYTES) {
      dst[c] = rowPixel(row, nullptr, line[0], 0, pal, frame, c);
    }
  }

  for (; c < OUT_W; c++) {
    dst[c] = rowPixel(row, row.b, r.bg, r.bg, pal, frame, c);
  }
}

// MAME sparklestar array: 17-bit LFSR, star where (shiftreg & 0xff) == 0xfe,
// index i = effy * 455 + x (455 = htotal). Stars in the visible game area
// only (MAME x 16..335, lines 0..239), packed (gameRow << 8) | column,
// sorted ascending. Draw where regs.sparkle[0] == 0 and the pixel is black.
template <class F>
inline void forEachStar(F f) {
  uint32_t sr = 0;
  for (uint32_t i = 0; i < (1u << 17) - 1; i++) {
    sr = (sr >> 1) | ((((sr >> 12) ^ ~sr) & 1u) << 16);
    if ((sr & 0xff) != 0xfe) continue;
    const uint32_t effy = i / 455, x = i % 455;
    if (effy >= 262 || x < 16 || x >= 336) continue;
    const uint32_t line = (effy + TOP) % 262;
    if (line >= (uint32_t)OUT_W) continue;
    f((319 - (x - 16)) << 8 | line);
  }
}

inline uint16_t starCount() {
  uint16_t n = 0;
  forEachStar([&n](uint32_t) { n++; });
  return n;
}

inline void buildStars(uint32_t *out) {
  uint16_t n = 0;
  forEachStar([&](uint32_t v) {
    uint16_t j = n++;
    while (j > 0 && out[j - 1] > v) {
      out[j] = out[j - 1];
      j--;
    }
    out[j] = v;
  });
}

}  // namespace gorf_video

#endif
