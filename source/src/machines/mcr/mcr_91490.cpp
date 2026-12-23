#include "../../catalog.h"
#if defined(GAME_DOTRON) || defined(GAME_TAPPER)

#include "mcr_91490.h"
#include <string.h>

// cpu_91490_map
static const uint16_t ROM_END = 0xe000;
static const uint16_t NVRAM_END = 0xe800;
static const uint16_t SPRITE_END = 0xec00;  // e800-e9ff, mirror 0x200
static const uint16_t SPRITE_MASK = 0x01ff;
static const uint16_t VIDEO_BASE = 0xf000;
static const uint16_t VIDEO_END = 0xf800;   // f800-ffff: palette, write only
static const uint16_t PALETTE_MASK = 0x007f;

static const int FIRST_STRIP = 3;  // panel strip of tile row 0

mcr91490::mcr91490(const Layout &layout, const Video &screen, const uint8_t *ssio_gain)
  : mcrBoard(layout, ssio_gain), screen(screen) { }

void mcr91490::attachGfx(const uint32_t (*tile_cells)[8], const uint32_t (*sprite_cells)[32]) {
  tiles = tile_cells;
  sprite_gfx = sprite_cells;

  const int codes = screen.sprite_codes;
  for (int n = 0; n < codes; n++) {
    uint32_t any = 0;
    for (int v = 0; v < screen.sprite_variants; v++) {
      for (int k = 0; k < 32; k++) {
        any |= sprite_gfx[v * codes + n][k];
      }
    }
    if (!any) {
      blank_sprites[n >> 6] |= (uint64_t)1 << (n & 63);
    }
  }
}

// ── main Z80 ──

// Main CPU: ROM, NVRAM and video RAM through the map; sprite RAM (512
// bytes, mirrored inside a page) and palette writes stay with ioRead /
// ioWrite.
void mcr91490::start() {
  mcrBoard::start();
  maps[0].mapRead(0x0000, ROM_END - 1, main_rom);
  maps[0].mapRead(ROM_END, NVRAM_END - 1, memory + MCR_MEM_NVRAM);
  maps[0].mapWrite(ROM_END, NVRAM_END - 1, memory + MCR_MEM_NVRAM);
  maps[0].mapRead(VIDEO_BASE, VIDEO_END - 1, memory + MCR_MEM_VIDEO);
  maps[0].mapWrite(VIDEO_BASE, VIDEO_END - 1, memory + MCR_MEM_VIDEO);
}

unsigned char HAL_HOT_CODE mcr91490::ioRead(unsigned short Addr) {
  if (current_cpu == 1) {
    return ssio.rd(Addr);
  }
  if (Addr >= NVRAM_END && Addr < SPRITE_END) {
    return memory[MCR_MEM_SPRITES + (Addr & SPRITE_MASK)];
  }
  return 0xff;  // ec00-efff unmapped, palette write only
}

void HAL_HOT_CODE mcr91490::ioWrite(unsigned short Addr, unsigned char Value) {
  if (current_cpu == 1) {
    ssio.wr(Addr, Value);
    return;
  }
  if (Addr < NVRAM_END) {
    return;  // ROM (NVRAM writes are mapped)
  }
  if (Addr < SPRITE_END) {
    memory[MCR_MEM_SPRITES + (Addr & SPRITE_MASK)] = Value;
    return;
  }
  if (Addr < VIDEO_END) {
    return;  // ec00-efff (video RAM writes are mapped)
  }
  // palette: color off / 2, bit 8 = off & 1 (mcr_paletteram9_w)
  const uint16_t off = Addr & PALETTE_MASK;
  palette9[off >> 1] = Value | ((off & 1) << 8);
}

// ── video core ──

// render_sprites_91464: the last RAM entry is on top, so the list starts there
void mcr91490::prepare_frame(void) {
  mcrBoard::prepare_frame();

  const int code_mask = screen.sprite_codes - 1;
  active_sprites = 0;
  for (int offs = SPRITE_BYTES - 4; offs >= 0; offs -= 4) {
    const uint8_t *sr = video.sprites + offs;
    const uint8_t code = (sr[2] + 256 * ((sr[1] >> 3) & 1)) & code_mask;
    if ((blank_sprites[code >> 6] >> (code & 63)) & 1) {
      continue;
    }
    sprite_S &s = sprite[active_sprites++];
    s.x = (uint8_t)(sr[3] - 3);    // MAME (sr[3] - 3) * 2 & 0x1ff, halved
    s.y = (uint8_t)(241 - sr[0]);  // MAME (241 - sr[0]) * 2 & 0x1ff, halved
    s.color = (~sr[1] & 3) << 4;
    s.flip_x = (sr[1] >> 4) & 1;
    s.flip_y = (sr[1] >> 5) & 1;
    s.code = code;
  }
}

// One strip = native tile row ty. Tile tx covers columns 8 * tx - X_FIRST
// .. +7, mirrored X_LAST - 7 - 8 * tx .. +7 (240: tx 1-30 visible, 256:
// 0-31). Mirrored gfx is stored mirrored, so both draw stored pixel c at
// the tile's column + c; flipx reads pixel 7 - c, flipy gfx row 7 - r.
void mcr91490::render_tiles(const blit::Strip &strip, int ty) {
  const bool mirror = screen.mirror == MIRROR_X;
  const uint16_t tile_mask = screen.tile_mask;
  for (int tx = X_FIRST / 8; tx <= X_LAST / 8; tx++) {
    const uint8_t *t = video.tiles + (ty * TILE_COLS + tx) * 2;
    const uint16_t w = t[0] | (t[1] << 8);
    const uint8_t flip = (((w >> 10) & 1) ? FLIP_PIXELS : FLIP_NONE) |
                         (((w >> 11) & 1) ? FLIP_ROWS : FLIP_NONE);
    const blit::Cells<uint32_t> tile = {tiles[w & tile_mask], 8, 8};
    const int col = mirror ? X_LAST - 7 - 8 * tx : 8 * tx - X_FIRST;
    blit::draw(strip, tile, col, strip.top, flip, video.pal + ((w >> 12) & 3) * 16, blit::ALL);
  }
}

// MAME render_sprites_91464: the topmost sprite claims every pixel with a
// non-zero pen, and draws it only if the low 3 bits are set (pen 8 lets the
// tile show through but still hides sprites below). Positions wrap at 256;
// full-res rows 0-1 (half-res Y 0) are clipped. Without a Y flip variant
// (tapper, unused by the game) rows are reversed, one full-res row off.
void mcr91490::render_sprites(int ty) {
  memset(claim, 0, sizeof(claim));

  const bool mirror = screen.mirror == MIRROR_X;
  const int codes = screen.sprite_codes;
  const int variant_mask = screen.sprite_variants - 1;  // 1: X flip, 3: X and Y flip

  for (int i = 0; i < active_sprites; i++) {
    const sprite_S &s = sprite[i];
    const uint16_t *pal = video.pal + s.color;
    // romconv sampling variant: (flip_y << 1 | flip_x) * codes + code
    const int variant = ((s.flip_y << 1) | s.flip_x) & variant_mask;
    const uint32_t *gfx = sprite_gfx[variant * codes + s.code];
    for (int r = 0; r < 8; r++) {
      const int y = ty * 8 + r;  // native Y
      const int j = (y - s.y) & 0xff;
      if (j >= 16 || y == 0) {
        continue;
      }
      const uint32_t *bits = gfx + 2 * (s.flip_y ? 15 - j : j);
      if (!(bits[0] | bits[1])) {
        continue;
      }
      uint16_t *dst = frame_buffer + r * OUT_WIDTH;
      for (int k = 0; k < 16; k++) {
        const int sk = s.flip_x ? 15 - k : k;  // stored pixel
        const uint8_t pen = (bits[sk >> 3] >> (4 * (sk & 7))) & 15;
        if (!pen) {
          continue;
        }
        const int x = (mirror ? s.x + 15 - k : s.x + k) & 0xff;  // native X of stored pixel k
        if (x < X_FIRST || x > X_LAST) {
          continue;
        }
        const int c = mirror ? X_LAST - x : x - X_FIRST;
        if (claim[r][c]) {
          continue;
        }
        claim[r][c] = 1;
        if (pen & 7) {
          dst[c] = pal[pen];
        }
      }
    }
  }
}

void mcr91490::render_row(short row) {
  const int ty = row - FIRST_STRIP;
  if (ty < 0 || ty >= TILE_ROWS) {
    memset(frame_buffer, 0, OUT_WIDTH * 8 * sizeof(uint16_t));
    return;
  }
  const blit::Strip strip(frame_buffer, OUT_WIDTH, 8 * row);
  render_tiles(strip, ty);
  render_sprites(ty);
}

#endif
