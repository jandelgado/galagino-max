#ifndef MCR_91490_H
#define MCR_91490_H

#include "../../hal/video_width.h"
#include "../../emulation/blit.h"
#include "mcr_board.h"

// MCR 91490 CPU board (Z80 at 5 MHz, MAME cpu_91490_map) with the 91464
// sprite board: dotron, tapper. Landscape screen, half resolution, rows
// cropped: native (X 0-255, Y 0-239) -> panel row Y + 24, column X - 8
// (X 8-247 visible; 256 wide on DVI), or 247 - X for a mirrored game
// (dotron, ORIENTATION_FLIP_X: romconv stores its graphics mirrored).
// Sprites (32x32) come downsampled to 16x16 from romconv, one variant per
// flip.
class mcr91490 : public mcrBoard {
public:
  const int renderWidth() override { return OUT_WIDTH; }
  const int renderBuffer() override { return OUT_WIDTH * 2 * 8; }

  void start() override;
  void prepare_frame(void) override;
  void render_row(short row) override;

protected:
  enum Mirror : uint8_t { MIRROR_NONE, MIRROR_X };

  // per game video constants
  struct Video {
    Mirror mirror;
    uint16_t tile_mask;        // code bits of a tile word
    uint16_t sprite_codes;     // power of 2, up to 256
    uint8_t sprite_variants;   // romconv sampling: 2 = per X flip, 4 = per X and Y flip
  };

  static const int MAIN_CYCLES = 83333;  // 5 MHz per 60 Hz field
  static const uint16_t SOUND_ROM_SIZE = 0x4000;  // SSIO ROM, 4 x 4 KB

  mcr91490(const Layout &layout, const Video &screen, const uint8_t *ssio_gain);

  // the game's decompressed ROM cells; finds the blank sprite codes
  void attachGfx(const uint32_t (*tile_cells)[8], const uint32_t (*sprite_cells)[32]);

  unsigned char ioRead(unsigned short Addr) override;
  void ioWrite(unsigned short Addr, unsigned char Value) override;

private:
  static constexpr int NATIVE_WIDTH = 256;
  // 240 columns: native x 8..247; 256 (DVI): all
  static constexpr int OUT_WIDTH = hal::fitWidth(NATIVE_WIDTH, 240);
  static constexpr int CROP = (NATIVE_WIDTH - OUT_WIDTH) / 2;
  static constexpr int X_FIRST = CROP, X_LAST = CROP + OUT_WIDTH - 1;
  static const int MAX_SPRITE_CODES = 256;

  void render_tiles(const blit::Strip &strip, int ty);
  void render_sprites(int ty);

  const Video &screen;

  // strip buffer, video core only: pixel taken by a higher sprite
  uint8_t claim[8][OUT_WIDTH];

  uint64_t blank_sprites[MAX_SPRITE_CODES / 64] = {};  // bit n: sprite code n has no pixels

  // Cached: hot path reads these per access.
  const uint32_t (*tiles)[8] = nullptr;
  const uint32_t (*sprite_gfx)[32] = nullptr;  // 16 x 16 cells
};

#endif
