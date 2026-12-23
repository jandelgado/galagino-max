#include "system1_collision.h"

#include <string.h>

using namespace system1_video;

namespace {

// pairs[b]: bit fgPri | bgPri << 2 set if the lookup PROM collides an opaque
// sprite pixel with that tile priority pair in mix latch bank b, for any
// fg/bg opacity. pr-5317: only priority 2-3 tiles collide, so units over
// other tiles skip the pixel lookups.
void collidingPairs(const uint8_t *prom, uint16_t *pairs) {
  pairs[0] = pairs[1] = 0;
  for (int p = 0; p < MIX_PRIORITIES; p++) {
    for (int o = 0; o < 4; o++) {
      const uint8_t v = prom[mixIndex(true, !(o & 1), (p & 3) << 6, !(o & 2), (p >> 2) << 6)];
      if (!(v & MIX_NO_COLLIDE)) {
        pairs[(v & MIX_BANK) != 0] |= 1 << p;
      }
    }
  }
}

// Bit n set if sprite n covers line y; next = first line after y where
// that changes
uint32_t spritesOn(const Sprite *list, int count, int y, int &next) {
  uint32_t on = 0;
  next = VIS_LINES;
  for (int n = 0; n < count; n++) {
    const Sprite &s = list[n];
    if (y >= s.bottom || s.top >= s.bottom) {
      continue;
    }
    const bool covers = y >= s.top;
    on |= (uint32_t)covers << n;
    const int edge = covers ? s.bottom : s.top;
    next = edge < next ? edge : next;
  }
  return on;
}

constexpr int PAGE_ROWS = PAGE_BYTES / 2 / PAGE_COLS;
constexpr int TILE_PRIORITIES = 4;  // per layer, MIX_PRIORITIES pairs

// Bit p of pris[row] set if a tile of mixer priority p is in that tile row
void rowPriorities(const uint8_t *page, uint8_t *pris) {
  for (int r = 0; r < PAGE_ROWS; r++) {
    uint8_t m = 0;
    for (int c = 0; c < PAGE_COLS; c++) {
      m |= 1 << (tileAt(page, r * PAGE_COLS + c).color >> 6);
    }
    pris[r] = m;
  }
}

// bgFor[fg priority mask] = bg priorities that collide with any of them
void collidingBg(uint16_t pairs, uint8_t *bgFor) {
  for (int m = 0; m < MIX_PRIORITIES; m++) {
    bgFor[m] = 0;
    for (int fp = 0; fp < TILE_PRIORITIES; fp++) {
      if (!(m & (1 << fp))) {
        continue;
      }
      for (int bp = 0; bp < TILE_PRIORITIES; bp++) {
        bgFor[m] |= ((pairs >> (fp | (bp << 2))) & 1) << bp;
      }
    }
  }
}

constexpr int UNITS_PER_BYTE = 4;               // sprite ROM byte
constexpr int TILE_UNITS = 2 * TILE_SIZE;

// the units of a ROM byte at x that lie in lineX0..lineX1
uint32_t clipUnits(int x, int lineX0, int lineX1) {
  uint32_t units = 0;
  for (int u = 0; u < UNITS_PER_BYTE; u++) {
    units |= (x + u >= lineX0 && x + u <= lineX1) << u;
  }
  return units;
}

// First unit right of the bg tile under unit x. bgMapX truncates toward 0:
// left of the scroll origin a column starts one unit early.
inline int bgTileEnd(int x, int scroll) {
  const int next = 2 * TILE_SIZE * ((((x - scroll) / 2) >> 3) + 1);
  return scroll + (next > 0 ? next : next - 1);
}

// pris[p][row] = rowPriorities of bg page p; pages repeat on System 1
void bgPriorities(const uint8_t *const *pages, uint8_t pris[BG_PAGES][PAGE_ROWS]) {
  for (int p = 0; p < BG_PAGES; p++) {
    int same = 0;
    while (pages[same] != pages[p]) {
      same++;
    }
    if (same < p) {
      memcpy(pris[p], pris[same], PAGE_ROWS);
      continue;
    }
    rowPriorities(pages[p], pris[p]);
  }
}

} // namespace

void Collision::reset() {
  memset(mix, 0, sizeof(mix));
  memset(spr, 0, sizeof(spr));
  memset(occupied, 0, sizeof(occupied));
  mixSummary = 0;
  sprSummary = 0;
}

void Collision::scan(const Frame &f) {
  // MAME skips the whole screen update while blanked
  if (f.videoMode & VIDEO_BLANK) {
    return;
  }

  Sprite list[SPRITES];
  const int count = decodeSprites(f.spriteRam, f.spriteBanks, list, spriteXOffset(f.board));
  Layers layers;
  readLayers(f.vram, f.board, f.vramPages ? f.vramPages - 1 : WINDOW_PAGE_MASK, layers);

  const uint8_t *fg = f.vram + fgPageOf(f.board) * PAGE_BYTES;
  const uint8_t *bgPages[BG_PAGES];
  for (int p = 0; p < BG_PAGES; p++) {
    bgPages[p] = f.vram + layers.bgPage[p] * PAGE_BYTES;
  }

  // Lines whose fg and bg tile rows hold no colliding priority pair skip
  // the mixer (SWAT: every line), and so do lines whose sprites all have
  // the latches of those pairs set (Heavy Metal: most).
  uint8_t fgPris[PAGE_ROWS], bgPris[BG_PAGES][PAGE_ROWS];
  uint8_t bgFor[MIX_BANKS][MIX_PRIORITIES];
  uint16_t pairs[MIX_BANKS];
  rowPriorities(fg, fgPris);
  bgPriorities(bgPages, bgPris);
  collidingPairs(f.prom, pairs);
  for (int b = 0; b < MIX_BANKS; b++) {
    collidingBg(pairs[b], bgFor[b]);
    openSprites[b] = 0;
    for (int n = 0; n < count; n++) {
      openSprites[b] |= (uint32_t)!(mixSummary && mix[b * SPRITES + n]) << n;
    }
  }

  uint32_t onLine = 0;
  int change = 0;  // next line where a sprite starts or ends
  for (int y = 0; y < VIS_LINES; y++) {
    if (y == change) {
      onLine = spritesOn(list, count, y, change);
    }

    const uint16_t by = bgMapY(y, layers.scrollY);
    const int pageRow = (by / PAGE_SIZE) * 2;
    const int row = (by % PAGE_SIZE) >> 3;
    const uint8_t fgRow = fgPris[y >> 3];
    const uint8_t bgRow = bgPris[pageRow][row] | bgPris[pageRow + 1][row];
    const bool mixes = ((onLine & openSprites[0]) && (bgFor[0][fgRow] & bgRow)) ||
                       ((onLine & openSprites[1]) && (bgFor[1][fgRow] & bgRow));
    if (!mixes && !(onLine & (onLine - 1))) {
      continue;  // at most one sprite: nothing to collide with
    }

    drawLine(f, list, onLine, y);
    if (!mixes) {
      memset(occupied, 0, sizeof(occupied));
      continue;
    }
    mixLine(f, onLine, y, &bgPages[pageRow], by, layers.rowScroll[(y >> 3) & (SCROLL_ROWS - 1)], bgFor);
  }
}

// Opaque units (bit 0 = x) of sprite n, all inside the line buffer. Units
// already taken collide with the sprite they belong to.
inline __attribute__((always_inline)) void Collision::addUnits(int n, int x, uint32_t units) {
  const int b = x & 31;
  uint32_t hits = (occupied[x >> 5] >> b) & units;
  occupied[x >> 5] |= units << b;
  if (b > 32 - UNITS_PER_BYTE && units >> (32 - b)) {
    uint32_t &next = occupied[(x >> 5) + 1];
    hits |= (next << (32 - b)) & units;
    next |= units >> (32 - b);
  }

  for (; hits; hits &= hits - 1) {
    spr[line[x + __builtin_ctz(hits)] + SPRITES * n] = 1;
    sprSummary = 1;
  }

  if (units == 0xf) {
    const uint32_t owner = n * 0x01010101u;  // memset would be a call
    memcpy(&line[x], &owner, UNITS_PER_BYTE);
    return;
  }
  for (; units; units &= units - 1) {
    line[x + __builtin_ctz(units)] = n;
  }
}

// Line buffer as the hardware: a pixel over an opaque one collides. A sprite
// ROM byte holds 2 pixels of 2 units each.
// onLine: bit n = sprite n covers line y.
void Collision::drawLine(const Frame &f, const Sprite *list, uint32_t onLine, int y) {
  const int lineX0 = 2 * f.vis.x0;
  const int lineX1 = 2 * f.vis.x1 + 1;

  for (; onLine; onLine &= onLine - 1) {
    const int n = __builtin_ctz(onLine);
    const Sprite &s = list[n];
    const uint8_t *bank = f.spriteRom + s.bank * SPRITE_BANK;
    uint16_t cur = rowAddr(s, y);
    const int delta = (cur & 0x8000) ? -1 : 1;
    const int end = s.x + MAX_ROW_BYTES * UNITS_PER_BYTE;
    for (int x = s.x; x < end && x <= lineX1; x += UNITS_PER_BYTE, cur += delta) {
      const uint8_t d = bank[cur & 0x7fff];
      if (d == 0) {
        continue;
      }

      const bool mirrored = cur & 0x8000;
      const uint8_t first = mirrored ? (d & 0x0f) : (d >> 4);
      const uint8_t second = mirrored ? (d >> 4) : (d & 0x0f);
      if (first == TRANSPARENT_ROW_END) {
        break;
      }
      const bool last = second == TRANSPARENT_ROW_END;
      uint32_t units = (first ? 0x3 : 0) | (second && !last ? 0xc : 0);
      if (x < lineX0 || x + UNITS_PER_BYTE - 1 > lineX1) {
        units &= clipUnits(x, lineX0, lineX1);
      }
      if (units) {
        const int skip = __builtin_ctz(units);  // x left of the line buffer
        addUnits(n, x + skip, units >> skip);
      }
      if (last) {
        break;
      }
    }
  }
}

// Mixer PROM under each opaque sprite pixel; empties the line buffer behind
// it. A run of units over one fg and one bg tile is skipped whole if their
// priorities can set no latch that is still clear for a sprite of the line.
// bgPages: left and right page of the bg line by, with its row's scroll.
// bgFor[bank][1 << fg priority]: bit p = bg priority p collides.
void Collision::mixLine(const Frame &f, uint32_t onLine, int y,
                                     const uint8_t *const *bgPages, uint16_t by, int scroll,
                                     const uint8_t (*bgFor)[MIX_PRIORITIES]) {
  const uint8_t *fgPage = f.vram + fgPageOf(f.board) * PAGE_BYTES;
  const int fgRow = (y >> 3) * PAGE_COLS;
  const int bgRow = ((by % PAGE_SIZE) >> 3) * PAGE_COLS;

  for (int w = 0; w < LINE_WORDS; w++) {
    const uint32_t word = occupied[w];
    occupied[w] = 0;

    for (int half = 0; half < 2; half++) {
      uint32_t bits = (word >> (half * TILE_UNITS)) & 0xffff;
      if (!bits) {
        continue;
      }
      const int col = 2 * w + half;
      const Tile ft = tileAt(fgPage, fgRow + col);
      const int fgPri = 1 << (ft.color >> 6);
      if (!(bgFor[0][fgPri] | bgFor[1][fgPri])) {
        continue;
      }

      const uint32_t *fgGfx = f.tiles[ft.code];
      const int x0 = col * TILE_UNITS;
      while (bits) {
        const int x = x0 + __builtin_ctz(bits);
        const uint16_t bx = bgMapX(x, scroll);
        const int end = bgTileEnd(x, scroll) - x0;
        uint32_t run = end < TILE_UNITS ? bits & ((1u << end) - 1) : bits;
        bits &= ~run;

        const Tile bt = tileAt(bgPages[bx / PAGE_SIZE], bgRow + ((bx >> 3) & (PAGE_COLS - 1)));
        const int bgPri = 1 << (bt.color >> 6);
        const uint32_t open = ((bgFor[0][fgPri] & bgPri) ? openSprites[0] : 0) |
                              ((bgFor[1][fgPri] & bgPri) ? openSprites[1] : 0);
        if (!(open & onLine)) {
          continue;
        }

        const uint32_t *bgGfx = f.tiles[bt.code];
        while (run) {
          const int u = x0 + __builtin_ctz(run);
          run &= run - 1;
          const int n = line[u];
          if (!((open >> n) & 1)) {
            continue;
          }
          const uint8_t fp = f.tiles.pixel(fgGfx, u / 2, y);
          const uint8_t bp = f.tiles.pixel(bgGfx, bgMapX(u, scroll), by);
          const uint8_t v = f.prom[mixIndex(true, fp, ft.color, bp, bt.color)];
          if (v & MIX_NO_COLLIDE) {
            continue;
          }

          const int bank = (v & MIX_BANK) != 0;
          mix[bank * SPRITES + n] = 1;
          mixSummary = 1;
          openSprites[bank] &= ~(1u << n);
        }
      }
    }
  }
}
