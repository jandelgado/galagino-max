#include <unity.h>

#include <stdio.h>
#include <string.h>

#include "../../src/emulation/blit.cpp"

// blit against a per-pixel reference: both depths, every flip, clip on all
// four edges, opaque / transparent / fast paths, span at every k, n.

static const int MAX_W = 256;
static const int GUARD = 64;  // pixels before and after the strip
static const uint16_t BACKGROUND = 0xaaaa;
static const int MAX_EL = 32;

static uint16_t buf[GUARD + MAX_W * blit::LINES + GUARD];
static uint16_t ref[GUARD + MAX_W * blit::LINES + GUARD];
static uint16_t pal[16];
static uint8_t pens[MAX_EL][MAX_EL];
static uint16_t cells16[MAX_EL * MAX_EL / 8];
static uint32_t cells32[MAX_EL * MAX_EL / 8];

void setUp(void) {}
void tearDown(void) {}

static void clear() {
  for (size_t i = 0; i < sizeof(buf) / sizeof(buf[0]); i++) {
    buf[i] = BACKGROUND;
    ref[i] = BACKGROUND;
  }
}

// pseudo-random pens with runs of pen 0, so whole zero words occur
static void makeElement(int w, int h, int depthBits, uint32_t seed) {
  const int penMask = (1 << depthBits) - 1;
  for (int r = 0; r < h; r++) {
    for (int c = 0; c < w; c++) {
      seed = seed * 1103515245u + 12345u;
      const bool zeroWord = ((r + c / 8) % 3) == 0;
      pens[r][c] = zeroWord ? 0 : (uint8_t)((seed >> 16) & penMask);
    }
  }

  // cells: a word per 8 pixels of a row, pixel 0 in the low bits
  const int bits = depthBits == 2 ? 2 : 4;
  for (int r = 0; r < h; r++) {
    for (int k = 0; k < w / 8; k++) {
      uint32_t word = 0;
      for (int i = 0; i < 8; i++) {
        word |= (uint32_t)pens[r][8 * k + i] << (bits * i);
      }
      cells16[r * (w / 8) + k] = (uint16_t)word;
      cells32[r * (w / 8) + k] = word;
    }
  }
}

static void reference(int width, int left, int right, int top, int w, int h, int x, int y,
                      uint8_t flip, uint16_t opaque) {
  for (int l = 0; l < blit::LINES; l++) {
    const int er = top + l - y;
    if (er < 0 || er >= h) {
      continue;
    }
    for (int px = left; px < right; px++) {
      const int ec = px - x;
      if (ec < 0 || ec >= w) {
        continue;
      }
      const int r = (flip & FLIP_ROWS) ? h - 1 - er : er;
      const int c = (flip & FLIP_PIXELS) ? w - 1 - ec : ec;
      const uint8_t p = pens[r][c];
      if ((opaque >> p) & 1) {
        ref[GUARD + l * width + px] = pal[p];
      }
    }
  }
}

static void check(const char *what) {
  TEST_ASSERT_EQUAL_HEX16_ARRAY_MESSAGE(ref, buf, sizeof(buf) / sizeof(buf[0]), what);
}

static void drawAll(int depthBits, int w, int h, int width, int top, uint16_t opaque,
                    int left = 0, int right = -1) {
  makeElement(w, h, depthBits, (uint32_t)(w * 31 + h * 7 + depthBits));
  blit::Strip s = {buf + GUARD, width, top};
  if (right >= 0) {
    s.left = (int16_t)left;
    s.right = (int16_t)right;
  }
  const blit::Cells<uint16_t> e16 = {cells16, (uint8_t)w, (uint8_t)h};
  const blit::Cells<uint32_t> e32 = {cells32, (uint8_t)w, (uint8_t)h};

  for (uint8_t flip = 0; flip < 4; flip++) {
    for (int y = top - h - 1; y <= top + blit::LINES + 1; y++) {
      for (int x = -w - 2; x <= width + 2; x += (x > 8 && x < width - w - 8) ? 37 : 1) {
        clear();
        reference(width, s.left, s.right, top, w, h, x, y, flip, opaque);
        if (depthBits == 2) {
          blit::draw(s, e16, x, y, flip, pal, opaque);
        } else {
          blit::draw(s, e32, x, y, flip, pal, opaque);
        }

        char what[128];
        snprintf(what, sizeof(what),
                 "bpp %d %dx%d width %d [%d, %d) flip %d x %d y %d opaque %04x", depthBits, w,
                 h, width, s.left, s.right, flip, x, y, opaque);
        check(what);
      }
    }
  }
}

static void sweep(int depthBits) {
  const uint16_t masks[] = {blit::ALL, 0xfffe, 0x5a5a, 0x0001, 0x0000};
  const int sizes[][2] = {{8, 8}, {16, 16}, {32, 16}, {8, 32}};
  const int widths[] = {224, 240};

  for (size_t m = 0; m < sizeof(masks) / sizeof(masks[0]); m++) {
    for (size_t z = 0; z < sizeof(sizes) / sizeof(sizes[0]); z++) {
      for (size_t wi = 0; wi < sizeof(widths) / sizeof(widths[0]); wi++) {
        drawAll(depthBits, sizes[z][0], sizes[z][1], widths[wi], 96, masks[m]);
      }
    }
  }
}

static void test_draw_2bpp(void) { sweep(2); }
static void test_draw_3bpp(void) { sweep(3); }
static void test_draw_4bpp(void) { sweep(4); }

// opaque fast path of 2bpp: the 4 pens are all pens
static void test_draw_2bpp_all_pens_opaque(void) {
  drawAll(2, 16, 16, 224, 0, 0x000f);
}

// clip window narrower than the strip (tp84 sprite bands): edges inside a
// word, a window narrower than a word, an empty one
static void test_draw_window(void) {
  const int windows[][2] = {{3, 77}, {16, 120}, {101, 104}, {50, 50}, {0, 224}};
  const uint16_t masks[] = {blit::ALL, 0xfffe, 0x5a5a};

  for (size_t wi = 0; wi < sizeof(windows) / sizeof(windows[0]); wi++) {
    for (size_t m = 0; m < sizeof(masks) / sizeof(masks[0]); m++) {
      drawAll(2, 16, 16, 224, 40, masks[m], windows[wi][0], windows[wi][1]);
      drawAll(4, 16, 16, 224, 40, masks[m], windows[wi][0], windows[wi][1]);
      drawAll(4, 8, 8, 224, 40, masks[m], windows[wi][0], windows[wi][1]);
    }
  }
}

// rows(): a line renderer picks rows itself
static void test_rows(void) {
  makeElement(16, 16, 4, 99);
  const blit::Strip s = {buf + GUARD, 224, 0};
  const blit::Cells<uint32_t> e = {cells32, 16, 16};

  for (uint8_t flip = 0; flip < 4; flip++) {
    clear();
    blit::rows(s, e, 100, 3, 5, 2, flip, pal, 0xfffe);

    // rows 5, 6 of the flipped element to lines 3, 4: as an element at
    // y = 3 - 5 = -2 drawn over lines 3, 4 only
    for (int l = 3; l < 5; l++) {
      for (int c = 0; c < 16; c++) {
        const int er = l + 2;
        const int r = (flip & FLIP_ROWS) ? 15 - er : er;
        const int cc = (flip & FLIP_PIXELS) ? 15 - c : c;
        const uint8_t p = pens[r][cc];
        if (p) {
          ref[GUARD + l * 224 + 100 + c] = pal[p];
        }
      }
    }
    check("rows");
  }
}

template <typename Word>
static void spanAll(int depthBits) {
  const int bits = depthBits == 2 ? 2 : 4;
  const int width = 224;
  const blit::Strip s = {buf + GUARD, width, 0};
  const uint16_t masks[] = {blit::ALL, 0xfffe, 0x00a5};

  for (size_t m = 0; m < sizeof(masks) / sizeof(masks[0]); m++) {
    for (int k = 0; k < 8; k++) {
      for (int n = 1; k + n <= 8; n++) {
        for (int x = -9; x <= width + 1; x += (x > 0 && x < width - 9) ? 53 : 1) {
          Word word = 0;
          for (int i = 0; i < 8; i++) {
            word |= (Word)(((i * 5 + k + n) & ((1 << depthBits) - 1)) << (bits * i));
          }

          clear();
          for (int i = 0; i < n; i++) {
            const int px = x + i;
            const uint8_t p = (word >> (bits * (k + i))) & ((1 << bits) - 1);
            if (px >= 0 && px < width && ((masks[m] >> p) & 1)) {
              ref[GUARD + 6 * width + px] = pal[p];
            }
          }
          blit::span(s, word, x, 6, (uint8_t)k, (uint8_t)n, pal, masks[m]);

          char what[64];
          snprintf(what, sizeof(what), "span bpp %d k %d n %d x %d", depthBits, k, n, x);
          check(what);
        }
      }
    }
  }
}

static void test_span_2bpp(void) { spanAll<uint16_t>(2); }
static void test_span_4bpp(void) { spanAll<uint32_t>(4); }

static void test_opaque_by_color(void) {
  const uint16_t p[4] = {0, 0x1234, 0, 0xffff};
  TEST_ASSERT_EQUAL_HEX16(0x000a, blit::opaqueByColor(p, 4));
  TEST_ASSERT_EQUAL_HEX16(0x0000, blit::opaqueByColor(p, 1));
}

int main(int, char **) {
  for (int p = 0; p < 16; p++) {
    pal[p] = (uint16_t)(0x1000 + p * 0x111);
  }

  UNITY_BEGIN();
  RUN_TEST(test_draw_2bpp);
  RUN_TEST(test_draw_3bpp);
  RUN_TEST(test_draw_4bpp);
  RUN_TEST(test_draw_2bpp_all_pens_opaque);
  RUN_TEST(test_draw_window);
  RUN_TEST(test_rows);
  RUN_TEST(test_span_2bpp);
  RUN_TEST(test_span_4bpp);
  RUN_TEST(test_opaque_by_color);
  return UNITY_END();
}
