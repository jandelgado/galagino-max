#include "blit.h"

#include "../hal/hal_attr.h"

// BLIT_NO_IRAM: flash, where RAM is scarcer than flash cache (RP2350)
#ifdef BLIT_NO_IRAM
#define BLIT_IRAM
#else
#define BLIT_IRAM HAL_FAST_CODE
#endif

namespace blit {

namespace {

// Pixel depth of a word type: 2bpp in uint16_t, 4bpp (3bpp) in uint32_t.
template <typename Word> struct Depth;

template <> struct Depth<uint16_t> {
  static const int BITS = 2;
  static const uint16_t ALL_PENS = 0x000f;
  static inline __attribute__((always_inline)) uint16_t reverse(uint16_t w) {
    return (uint16_t)(rev2bpp(w) >> 16);
  }
};

template <> struct Depth<uint32_t> {
  static const int BITS = 4;
  static const uint16_t ALL_PENS = 0xffff;
  static inline __attribute__((always_inline)) uint32_t reverse(uint32_t w) {
    return rev4bpp(w);
  }
};

// How the pens of an element are tested, decided once per element: every
// pen drawn, all but pen 0, or by the mask
enum Mode { SOLID, SKIP0, MASK };

template <typename Word>
inline __attribute__((always_inline)) Mode modeOf(uint16_t opaque) {
  const uint16_t pens = opaque & Depth<Word>::ALL_PENS;
  if (pens == Depth<Word>::ALL_PENS) {
    return SOLID;
  }
  if (pens == (Depth<Word>::ALL_PENS & ~1u)) {
    return SKIP0;
  }
  return MASK;
}

template <Mode M>
inline __attribute__((always_inline)) void pixel(uint16_t *d, uint32_t p, const uint16_t *pal,
                                                 uint16_t opaque) {
  if (M == SOLID || (M == SKIP0 && p) || (M == MASK && ((opaque >> p) & 1))) {
    *d = pal[p];
  }
}

// 8 pixels of w (pixel 0 in the low bits) to d
template <typename Word, Mode M>
inline __attribute__((always_inline)) void put8(uint16_t *d, uint32_t w, const uint16_t *pal,
                                                uint16_t opaque) {
  const int b = Depth<Word>::BITS;
  const uint32_t pen = (1u << b) - 1;

  // all pixels transparent pen 0
  if ((M == SKIP0 || (M == MASK && !(opaque & 1))) && !w) {
    return;
  }

  pixel<M>(d + 0, w & pen, pal, opaque);
  pixel<M>(d + 1, (w >> b) & pen, pal, opaque);
  pixel<M>(d + 2, (w >> 2 * b) & pen, pal, opaque);
  pixel<M>(d + 3, (w >> 3 * b) & pen, pal, opaque);
  pixel<M>(d + 4, (w >> 4 * b) & pen, pal, opaque);
  pixel<M>(d + 5, (w >> 5 * b) & pen, pal, opaque);
  pixel<M>(d + 6, (w >> 6 * b) & pen, pal, opaque);
  pixel<M>(d + 7, (w >> 7 * b) & pen, pal, opaque);
}

// n pixels of w to d: clipped words and spans
template <typename Word, Mode M>
inline __attribute__((always_inline)) void putN(uint16_t *d, uint32_t w, int n,
                                                const uint16_t *pal, uint16_t opaque) {
  const int b = Depth<Word>::BITS;
  const uint32_t pen = (1u << b) - 1;
  for (int i = 0; i < n; i++, w >>= b) {
    pixel<M>(d + i, w & pen, pal, opaque);
  }
}

template <typename Word, Mode M>
inline __attribute__((always_inline)) void rowsM(const Strip &s, const Cells<Word> &e, int x,
                                                 uint8_t line, uint8_t first, uint8_t n,
                                                 uint8_t flip, const uint16_t *pal,
                                                 uint16_t opaque) {
  // locals: the pixel writes may alias the strip's int16_t fields
  const int width = s.width;
  const int left = s.left, right = s.right;
  const int b = Depth<Word>::BITS;
  const int wpr = e.w >> 3;
  const bool mirror = flip & FLIP_PIXELS;
  int step = wpr;
  const Word *src = e.cells + first * wpr;
  if (flip & FLIP_ROWS) {
    src = e.cells + (e.h - 1 - first) * wpr;
    step = -wpr;
  }
  uint16_t *dst = s.pixels + line * width;

  // inside the clip window: no clip test per word
  if (x >= left && x + e.w <= right) {
    dst += x;

    // 8 pixels wide (tiles): one word per row
    if (wpr == 1) {
      for (int r = 0; r < n; r++, src += step, dst += width) {
        put8<Word, M>(dst, mirror ? Depth<Word>::reverse(*src) : *src, pal, opaque);
      }
      return;
    }

    if (mirror) {
      for (int r = 0; r < n; r++, src += step, dst += width) {
        for (int k = 0; k < wpr; k++) {
          put8<Word, M>(dst + 8 * k, Depth<Word>::reverse(src[wpr - 1 - k]), pal, opaque);
        }
      }
      return;
    }
    for (int r = 0; r < n; r++, src += step, dst += width) {
      for (int k = 0; k < wpr; k++) {
        put8<Word, M>(dst + 8 * k, src[k], pal, opaque);
      }
    }
    return;
  }

  // words with a pixel inside the window: word k covers [x + 8k, x + 8k + 8)
  const int k0 = x < left ? (left - x) >> 3 : 0;
  int k1 = (right - x + 7) >> 3;
  if (k1 > wpr) {
    k1 = wpr;
  }

  for (int r = 0; r < n; r++, src += step, dst += width) {
    for (int k = k0; k < k1; k++) {
      const Word w = mirror ? Depth<Word>::reverse(src[wpr - 1 - k]) : src[k];
      const int px = x + 8 * k;
      if (px >= left && px + 8 <= right) {
        put8<Word, M>(dst + px, w, pal, opaque);
        continue;
      }

      // the part of the word inside [left, right)
      const int lo = px > left ? px : left;
      const int hi = px + 8 < right ? px + 8 : right;
      putN<Word, M>(dst + lo, (uint32_t)w >> ((lo - px) * b), hi - lo, pal, opaque);
    }
  }
}

template <typename Word>
inline __attribute__((always_inline)) void rowsT(const Strip &s, const Cells<Word> &e, int x,
                                                uint8_t line, uint8_t first, uint8_t n,
                                                uint8_t flip, const uint16_t *pal,
                                                uint16_t opaque) {
  if (x >= s.right || x + e.w <= s.left) {
    return;
  }

  switch (modeOf<Word>(opaque)) {
    case SOLID:
      rowsM<Word, SOLID>(s, e, x, line, first, n, flip, pal, opaque);
      return;
    case SKIP0:
      rowsM<Word, SKIP0>(s, e, x, line, first, n, flip, pal, opaque);
      return;
    case MASK:
      rowsM<Word, MASK>(s, e, x, line, first, n, flip, pal, opaque);
      return;
  }
}

// element rows inside the strip; false: none
template <typename Word>
inline __attribute__((always_inline)) bool clipRows(const Strip &s, const Cells<Word> &e, int y,
                                                    int &line, int &first, int &n) {
  first = s.top - y;
  line = 0;
  if (first < 0) {
    line = -first;
    first = 0;
  }
  int end = s.top + LINES - y;
  if (end > e.h) {
    end = e.h;
  }
  n = end - first;
  return n > 0;
}

template <typename Word>
inline __attribute__((always_inline)) void spanT(const Strip &s, Word cell, int x, uint8_t line,
                                                uint8_t k, uint8_t n, const uint16_t *pal,
                                                uint16_t opaque) {
  int from = k;
  int count = n;
  if (x < s.left) {
    from += s.left - x;
    count -= s.left - x;
    x = s.left;
  }
  if (x + count > s.right) {
    count = s.right - x;
  }
  if (count <= 0) {
    return;
  }

  // the mask test covers every mode
  putN<Word, MASK>(s.pixels + line * s.width + x, (uint32_t)cell >> (from * Depth<Word>::BITS),
                   count, pal, opaque);
}

}  // namespace

// The public overloads: one IRAM copy per word type (a section attribute on
// a template is lost on its instances).
BLIT_IRAM void draw(const Strip &s, const Cells<uint16_t> &e, int x, int y, uint8_t flip,
                        const uint16_t *pal, uint16_t opaque) {
  int line, first, n;
  if (clipRows(s, e, y, line, first, n)) {
    rows(s, e, x, line, first, n, flip, pal, opaque);
  }
}

BLIT_IRAM void draw(const Strip &s, const Cells<uint32_t> &e, int x, int y, uint8_t flip,
                        const uint16_t *pal, uint16_t opaque) {
  int line, first, n;
  if (clipRows(s, e, y, line, first, n)) {
    rows(s, e, x, line, first, n, flip, pal, opaque);
  }
}

// noinline: draw() calls it, so IRAM holds one copy of the drawing code
__attribute__((noinline)) BLIT_IRAM void rows(const Strip &s, const Cells<uint16_t> &e, int x,
                                              uint8_t line, uint8_t first, uint8_t n,
                                              uint8_t flip, const uint16_t *pal,
                                              uint16_t opaque) {
  rowsT(s, e, x, line, first, n, flip, pal, opaque);
}

__attribute__((noinline)) BLIT_IRAM void rows(const Strip &s, const Cells<uint32_t> &e, int x,
                                              uint8_t line, uint8_t first, uint8_t n,
                                              uint8_t flip, const uint16_t *pal,
                                              uint16_t opaque) {
  rowsT(s, e, x, line, first, n, flip, pal, opaque);
}

BLIT_IRAM void span(const Strip &s, uint16_t cell, int x, uint8_t line, uint8_t k, uint8_t n,
                        const uint16_t *pal, uint16_t opaque) {
  spanT(s, cell, x, line, k, n, pal, opaque);
}

BLIT_IRAM void span(const Strip &s, uint32_t cell, int x, uint8_t line, uint8_t k, uint8_t n,
                        const uint16_t *pal, uint16_t opaque) {
  spanT(s, cell, x, line, k, n, pal, opaque);
}

uint16_t opaqueByColor(const uint16_t *pal, uint8_t pens) {
  uint16_t mask = 0;
  for (int p = 0; p < pens; p++) {
    if (pal[p]) {
      mask |= 1u << p;
    }
  }
  return mask;
}

}  // namespace blit
