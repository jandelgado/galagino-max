#include <string.h>
#include <unity.h>

#include "../../src/machines/system1/system1_video.h"

using namespace system1_video;

static uint8_t bank[SPRITE_BANK];
static uint16_t MAP[64];  // identity tile map

void setUp(void) {
  memset(bank, 0, sizeof(bank));
  for (int i = 0; i < 64; i++) {
    MAP[i] = i;
  }
}
void tearDown(void) {}

// ROT270: row = 271 - x for both visareas, x0 is the bottom row
static void test_visarea_rows(void) {
  TEST_ASSERT_EQUAL(263, rowOfX(VISAREA_SCROLL.x0));
  TEST_ASSERT_EQUAL(24, rowOfX(VISAREA_SCROLL.x1));
  TEST_ASSERT_EQUAL(271, rowOfX(VISAREA_FULL.x0));
  TEST_ASSERT_EQUAL(16, rowOfX(VISAREA_FULL.x1));
  TEST_ASSERT_EQUAL(100, xOfRow(rowOfX(100)));
}

static void test_scroll_regs(void) {
  TEST_ASSERT_EQUAL(0x123 + 28, bgScroll(0x23, 0x01));
  TEST_ASSERT_EQUAL(-1 + 28, bgScroll(0xff, 0xff));
}

// MAME: ((x - scroll) / 2) & 0x1ff, C division truncates toward zero
static void test_bg_col_negative(void) {
  TEST_ASSERT_EQUAL(0, bgCol(16, 15));
  TEST_ASSERT_EQUAL(0, bgCol(16, 17));
  TEST_ASSERT_EQUAL(255, bgCol(16, 19));
  TEST_ASSERT_EQUAL(10, bgCol(532, 0));
}

static void test_tile_decode(void) {
  const uint8_t page[4] = {0, 0, 0x34, 0x92};
  const Tile t = tileAt(page, 1);
  TEST_ASSERT_EQUAL_HEX16(0xa34, t.code);
  TEST_ASSERT_EQUAL_HEX8(0x91, t.color);
  TEST_ASSERT_EQUAL_HEX16(0x8d, tilePen(t.color, 5));
}

static void test_mix_index(void) {
  // sprite transparent, fg transparent prio 2, bg pixel 3 prio 1
  TEST_ASSERT_EQUAL_HEX8(0x2b, mixIndex(false, 0, 0x80, 3, 0x40));
  TEST_ASSERT_EQUAL_HEX8(0x10, mixIndex(true, 1, 0x00, 0, 0x00));
}

static void test_tile_pixel(void) {
  uint32_t tiles[2][8] = {};
  tiles[0][3] = 5u << 3;  // column 3, row 6 = pen 5
  const uint16_t map[2] = {1, 0};  // code 1 -> unique tile 0
  uint8_t page[PAGE_BYTES] = {};
  page[2 * (1 * PAGE_COLS + 2)] = 0x21;  // tile (col 2, row 1): code 0x21 & mask = 1, color 1
  uint8_t color = 0;
  TEST_ASSERT_EQUAL(5, tilePixel(page, TileSet{tiles, map, 1}, 2 * 8 + 3, 1 * 8 + 6, color));
  TEST_ASSERT_EQUAL(1, color);
}

// ROT0 games store tiles by row: same pixels through tilePixel
static void test_tile_pixel_layouts(void) {
  uint32_t byColumn[1][8] = {};
  uint32_t byRow[1][8] = {};
  for (int x = 0; x < 8; x++) {
    for (int y = 0; y < 8; y++) {
      const uint32_t pen = (x * 3 + y * 5) & 7;
      byColumn[0][x] |= pen << (3 * (7 - y));
      byRow[0][y] |= pen << (3 * (7 - x));
    }
  }
  const uint16_t map[1] = {0};
  const uint8_t page[PAGE_BYTES] = {};
  const TileSet col = {byColumn, map, 0, TILES_BY_COLUMN};
  const TileSet row = {byRow, map, 0, TILES_BY_ROW};
  for (int x = 0; x < 8; x++) {
    for (int y = 0; y < 8; y++) {
      uint8_t color;
      TEST_ASSERT_EQUAL(tilePixel(page, col, x, y, color), tilePixel(page, row, x, y, color));
    }
  }
}

static void test_decode_sprites(void) {
  uint8_t ram[SPRITES * SPRITE_BYTES] = {};
  const uint8_t e[SPRITE_BYTES] = {0x0f, 0x1f, 0x34, 0xe1, 0x20, 0x00, 0x00, 0x40};
  memcpy(ram, e, sizeof(e));
  ram[SPRITE_BYTES] = 0xff;  // ends the list
  Sprite s[SPRITES];
  TEST_ASSERT_EQUAL(1, decodeSprites(ram, 8, s));
  TEST_ASSERT_EQUAL(16, s[0].top);
  TEST_ASSERT_EQUAL(32, s[0].bottom);
  TEST_ASSERT_EQUAL(0x134, s[0].x);
  TEST_ASSERT_EQUAL(7, s[0].bank);
  TEST_ASSERT_EQUAL_HEX16(0x4020, rowAddr(s[0], 16));
  TEST_ASSERT_EQUAL_HEX16(0x4040, rowAddr(s[0], 17));
  TEST_ASSERT_EQUAL(0x9a, spriteX(0x134));
  TEST_ASSERT_EQUAL(0, decodeSprites(ram + SPRITE_BYTES, 8, s));
}

struct Px { int n; uint8_t c[300]; };

static void test_walk_row_forward(void) {
  bank[0x10] = 0x12;
  bank[0x11] = 0x3f;
  Px p = {};
  TEST_ASSERT_EQUAL(3, walkRow(bank, 0x0010, [&](int i, uint8_t c) { p.c[i] = c; p.n++; }));
  TEST_ASSERT_EQUAL(3, p.n);
  TEST_ASSERT_EQUAL(1, p.c[0]);
  TEST_ASSERT_EQUAL(3, p.c[2]);
}

// address bit 15: walk backwards, low nibble first
static void test_walk_row_mirrored(void) {
  bank[0x11] = 0x21;
  bank[0x10] = 0xf3;
  Px p = {};
  TEST_ASSERT_EQUAL(3, walkRow(bank, 0x8011, [&](int i, uint8_t c) { p.c[i] = c; }));
  TEST_ASSERT_EQUAL(1, p.c[0]);
  TEST_ASSERT_EQUAL(2, p.c[1]);
  TEST_ASSERT_EQUAL(3, p.c[2]);
}

static void test_walk_row_unterminated(void) {
  memset(bank, 0x11, sizeof(bank));
  TEST_ASSERT_EQUAL(2 * MAX_ROW_BYTES, walkRow(bank, 0x0000, [](int, uint8_t) {}));
}

static uint32_t rnd(void) {
  static uint32_t s = 12345;
  s = s * 1103515245u + 12345u;
  return s >> 8;
}

// walkSpan = the pixels of walkRow inside [from, to], for rows that end
// before, inside and after the span, forward and mirrored
static void test_walk_span_matches_walk_row(void) {
  static uint8_t bank[0x8000];
  for (int round = 0; round < 4000; round++) {
    const uint16_t addr = (rnd() & 0x7fff) | ((round & 1) ? 0x8000 : 0);
    const int len = rnd() % 40;  // bytes until the end nibble
    const int delta = (addr & 0x8000) ? -1 : 1;
    for (int n = 0; n < 48; n++) {
      uint8_t d = rnd();
      d = (d & 0x0f) == 0x0f ? d & 0xf7 : d;  // no end nibble by chance
      d = (d >> 4) == 0x0f ? d & 0x7f : d;
      if (n == len) {
        d |= (rnd() & 1) ? 0x0f : 0xf0;
      }
      bank[(uint16_t)(addr + n * delta) & 0x7fff] = d;
    }

    const int from = rnd() % 70, to = from + rnd() % 12;
    uint8_t want[128], got[128];
    memset(want, 0xee, sizeof(want));
    memset(got, 0xee, sizeof(got));
    walkRow(bank, addr, [&](int i, uint8_t c) {
      if (i >= from && i <= to) {
        want[i] = c;
      }
    });
    walkSpan(bank, addr, from, to, [&](int i, uint8_t c) {
      TEST_ASSERT_TRUE(i >= from && i <= to);
      got[i] = c;
    });
    TEST_ASSERT_EQUAL_HEX8_ARRAY(want, got, sizeof(want));
  }
}

static void fill(int16_t *rows, int scroll) {
  for (int r = 0; r < SCROLL_ROWS; r++) {
    rows[r] = scroll;
  }
}

// MAME video_update_common for one output line: per pixel fg, bg and
// sprite pens through the lookup PROM
static void referenceLine(const LineSrc &f, const uint8_t *prom, int x, uint16_t *out) {
  for (int y = 0; y < VIS_LINES; y++) {
    uint8_t fgColor, bgColor;
    const uint8_t fp = tilePixel(f.fgPage, f.tiles, x, y, fgColor);
    const uint8_t bp = tilePixel(f.bgPages[0], f.tiles, bgCol(2 * x, f.rowScroll[0]),
                                 bgY(y, f.scrollY), bgColor);
    const uint16_t spr = out[y];
    const uint8_t source = prom[mixIndex(spr != 0, fp, fgColor, bp, bgColor)] & MIX_SOURCE;
    if (source == 0) {
      out[y] = f.pal[spr];
    } else if (source == 1) {
      out[y] = f.pal[FG_PENS | tilePen(fgColor, fp)];
    } else {
      out[y] = f.pal[BG_PENS | tilePen(bgColor, bp)];
    }
  }
}

// random PROM, pages, scroll and sprite pens; half the tiles transparent so
// fg-free tiles take the fast path
static void test_render_line(void) {
  static uint32_t tiles[64][8];
  static uint8_t fgPage[PAGE_BYTES], bgPage[PAGE_BYTES], prom[256];
  static uint16_t pal[0x600];
  uint16_t sel[16];

  for (int round = 0; round < 200; round++) {
    for (int t = 0; t < 64; t++) {
      for (int c = 0; c < 8; c++) {
        tiles[t][c] = t < 32 ? 0 : rnd() & rnd() & 0xffffff;
      }
    }
    for (int i = 0; i < PAGE_BYTES; i++) {
      fgPage[i] = rnd();
      bgPage[i] = rnd();
    }
    // odd rounds: fg transparent, no sprite always shows bg, as in pr-5317
    for (int i = 0; i < 256; i++) {
      prom[i] = rnd();
      if ((round & 1) && (i & 3) == 3) {
        prom[i] = (prom[i] & ~MIX_SOURCE) | 2;
      }
    }
    for (int i = 0; i < 0x600; i++) {
      pal[i] = rnd();
    }
    const bool clearShowsBg = buildMixSel(prom, sel);
    TEST_ASSERT_TRUE(clearShowsBg || !(round & 1));

    // System 1: one bg page, one scroll for all rows
    int16_t rows[SCROLL_ROWS];
    fill(rows, (int)(rnd() % 1024) - 512);
    const LineSrc f = {fgPage, {bgPage, bgPage, bgPage, bgPage}, {tiles, MAP, 63}, pal, sel,
                       clearShowsBg, rows, (uint8_t)rnd()};
    const int x = rnd() % 256;
    const uint32_t sprTiles = rnd() & rnd() & rnd();

    uint16_t want[VIS_LINES] = {}, got[VIS_LINES] = {};
    for (int y = 0; y < VIS_LINES; y++) {
      if ((sprTiles >> (y / TILE_SIZE)) & 1) {
        want[y] = got[y] = (rnd() & 1) ? rnd() % 0x200 : 0;
      }
    }
    referenceLine(f, prom, x, want);
    renderLine(f, x, sprTiles, got);
    TEST_ASSERT_EQUAL_HEX16_ARRAY(want, got, VIS_LINES);
  }
}

// ROT0 reference: one native line y, out[i] = bg and sprite pens at native
// x0 + i, fg at fgX0 + i (HUD lines), sprite pens already in out
static void referenceRow(const LineSrc &f, const uint8_t *prom, int y, int x0, int fgX0, int n,
                         uint16_t *out) {
  for (int i = 0; i < n; i++) {
    const int x = x0 + i;
    uint8_t fgColor, bgColor;
    const uint8_t fp = tilePixel(f.fgPage, f.tiles, fgX0 + i, y, fgColor);
    const uint8_t bp = tilePixel(f.bgPages[0], f.tiles, bgCol(2 * x, f.rowScroll[0]),
                                 bgY(y, f.scrollY), bgColor);
    const uint16_t spr = out[i];
    const uint8_t source = prom[mixIndex(spr != 0, fp, fgColor, bp, bgColor)] & MIX_SOURCE;
    if (source == 0) {
      out[i] = f.pal[spr];
    } else if (source == 1) {
      out[i] = f.pal[FG_PENS | tilePen(fgColor, fp)];
    } else {
      out[i] = f.pal[BG_PENS | tilePen(bgColor, bp)];
    }
  }
}

// random pages, PROM, scroll (odd and negative), window start and sprite
// pens over tiles stored by row; sprCols marks the native tile columns
static void test_render_row(void) {
  static uint32_t tiles[64][8];
  static uint8_t fgPage[PAGE_BYTES], bgPage[PAGE_BYTES], prom[256];
  static uint16_t pal[0x600];
  uint16_t sel[16];

  for (int round = 0; round < 400; round++) {
    for (int t = 0; t < 64; t++) {
      for (int c = 0; c < 8; c++) {
        tiles[t][c] = t < 32 ? 0 : rnd() & rnd() & 0xffffff;
      }
    }
    for (int i = 0; i < PAGE_BYTES; i++) {
      fgPage[i] = rnd();
      bgPage[i] = rnd();
    }
    for (int i = 0; i < 256; i++) {
      prom[i] = rnd();
      if ((round & 1) && (i & 3) == 3) {
        prom[i] = (prom[i] & ~MIX_SOURCE) | 2;
      }
    }
    for (int i = 0; i < 0x600; i++) {
      pal[i] = rnd();
    }
    const bool clearShowsBg = buildMixSel(prom, sel);
    int16_t rows[SCROLL_ROWS];
    fill(rows, (int)(rnd() % 1024) - 512);
    const LineSrc f = {fgPage, {bgPage, bgPage, bgPage, bgPage}, {tiles, MAP, 63, TILES_BY_ROW},
                       pal, sel, clearShowsBg, rows, (uint8_t)rnd()};
    const int y = rnd() % VIS_LINES;
    const bool full = round % 4 == 0;  // HUD rows render all 256 columns
    const int x0 = full ? 0 : rnd() % 17;
    const int n = full ? 256 : 240;
    const int fgX0 = full || (round & 2) ? x0 : rnd() % 17;  // HUD line: fg window apart
    const uint32_t sprCols = rnd() & rnd();

    uint16_t want[256] = {}, got[256] = {}, pens[256] = {};
    for (int i = 0; i < n; i++) {
      if ((sprCols >> ((x0 + i) / TILE_SIZE)) & 1) {
        want[i] = pens[i] = (rnd() & 1) ? rnd() % 0x200 : 0;
      }
    }
    referenceRow(f, prom, y, x0, fgX0, n, want);
    renderRow(f, y, x0, fgX0, n, sprCols, pens, got);
    TEST_ASSERT_EQUAL_HEX16_ARRAY(want, got, n);
  }
}

// ROT0 sprite line: pens clipped to the window, sprCols per native tile column
static void test_sprite_row_clip(void) {
  static uint8_t bank[SPRITE_BANK] = {};
  bank[0x10] = 0x12;  // pixels 1, 2
  bank[0x11] = 0x30;  // pixel 3, transparent 0
  bank[0x12] = 0xff;  // end
  Sprite s = {};
  s.top = 5;
  s.bottom = 6;
  s.stride = 0;
  s.addr = 0x10;
  uint16_t out[240] = {};

  // pixels at native x 6..9 (x 9 transparent), window starts at 7
  const uint32_t cols = spriteRow(bank, s, 6, 0x20, 5, 7, 240, out);
  TEST_ASSERT_EQUAL_HEX16(0x22, out[0]);  // x 7
  TEST_ASSERT_EQUAL_HEX16(0x23, out[1]);  // x 8
  TEST_ASSERT_EQUAL_HEX16(0, out[2]);     // x 9 transparent
  TEST_ASSERT_EQUAL_HEX32(0x3, cols);     // tiles 0 (x 7) and 1 (x 8)

  // right edge: native x 254..257, window 16..255 -> output 238, 239 only
  memset(out, 0, sizeof(out));
  const uint32_t right = spriteRow(bank, s, 254, 0x10, 5, 16, 240, out);
  TEST_ASSERT_EQUAL_HEX16(0x11, out[238]);
  TEST_ASSERT_EQUAL_HEX16(0x12, out[239]);
  TEST_ASSERT_EQUAL_HEX32(1u << 31, right);

  // line outside the sprite: nothing
  memset(out, 0, sizeof(out));
  TEST_ASSERT_EQUAL_HEX32(0, spriteRow(bank, s, 100, 0x10, 6, 0, 240, out));
  TEST_ASSERT_EQUAL_HEX16(0, out[100]);
}

// player x 8..248 maps onto the window range, no player -> centered
static void test_window_target(void) {
  const Window w = {5, 10, 0, 24, 5};
  TEST_ASSERT_EQUAL(7, windowTarget(w, NO_PLAYER));
  TEST_ASSERT_EQUAL(5, windowTarget(w, 0));
  TEST_ASSERT_EQUAL(5, windowTarget(w, 8));
  TEST_ASSERT_EQUAL(10, windowTarget(w, 248));
  TEST_ASSERT_EQUAL(10, windowTarget(w, 255));
  for (int x = 1; x < 256; x++) {
    TEST_ASSERT_TRUE(windowTarget(w, x) >= windowTarget(w, x - 1));
  }
  const Window fixed = {8, 8, NO_PLAYER, 0, 0};
  TEST_ASSERT_EQUAL(8, windowTarget(fixed, 128));
}

// player missing for a few frames (blink, respawn): the target holds, so the
// window does not shake between the player and the center
static void test_window_holds_missing_player(void) {
  const Window w = {5, 10, 0, 24, 5};
  WindowFollow follow = {};
  TEST_ASSERT_EQUAL(10, follow.target(w, 248));
  for (int i = 0; i < PLAYER_LOST_FRAMES; i++) {
    TEST_ASSERT_EQUAL(10, follow.target(w, NO_PLAYER));
  }
  TEST_ASSERT_EQUAL(7, follow.target(w, NO_PLAYER));  // gone for good: center
  TEST_ASSERT_EQUAL(5, follow.target(w, 8));
}

// 1 px per frame toward the target: respawns and screen flips do not jump
static void test_window_ease(void) {
  TEST_ASSERT_EQUAL(6, easeWindow(5, 10));
  TEST_ASSERT_EQUAL(9, easeWindow(10, 5));
  TEST_ASSERT_EQUAL(7, easeWindow(7, 7));
}

int main(int, char **) {
  UNITY_BEGIN();
  RUN_TEST(test_visarea_rows);
  RUN_TEST(test_scroll_regs);
  RUN_TEST(test_bg_col_negative);
  RUN_TEST(test_tile_decode);
  RUN_TEST(test_mix_index);
  RUN_TEST(test_tile_pixel);
  RUN_TEST(test_tile_pixel_layouts);
  RUN_TEST(test_decode_sprites);
  RUN_TEST(test_walk_row_forward);
  RUN_TEST(test_walk_row_mirrored);
  RUN_TEST(test_walk_row_unterminated);
  RUN_TEST(test_walk_span_matches_walk_row);
  RUN_TEST(test_render_line);
  RUN_TEST(test_render_row);
  RUN_TEST(test_sprite_row_clip);
  RUN_TEST(test_window_target);
  RUN_TEST(test_window_ease);
  RUN_TEST(test_window_holds_missing_player);
  return UNITY_END();
}
