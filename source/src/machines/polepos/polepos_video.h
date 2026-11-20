#ifndef POLEPOS_VIDEO_H
#define POLEPOS_VIDEO_H

#include <stdint.h>

#include "../../hal/video_width.h"

// Pole Position video, MAME namco/polepos_v.cpp. ROT0, 256 x 224 (screen
// lines 16..239). Per line, back to front:
//
//   line < 128:  background, 64 x 16 chars, horizontal scroll
//   line >= 128: road, 8 pixel chunks from the road ROMs
//   64 zoomed sprites (16x16 or 32x32 source), later ones on top
//   alpha, 32 x 32 chars, fixed, over everything
//
// 128V: the lower half (road, sprites starting at line >= 128, alpha rows
// >= 16) takes its colours from the second half of the palette.
namespace polepos_video {

constexpr int NATIVE_WIDTH = 256;
constexpr int OUT_WIDTH = hal::fitWidth(NATIVE_WIDTH, 240);
constexpr int CROP_LEFT = (NATIVE_WIDTH - OUT_WIDTH) / 2;   // 8 on SPI, 0 on DVI
constexpr int FIRST_STRIP = 4;                              // native lines 16..239
constexpr int VIS_TOP = 16;
constexpr int VIS_LINES = 224;
constexpr int STRIP_LINES = 8;
constexpr int LINE_128V = 128;
constexpr int SPRITES = 64;
constexpr int ROAD_LINES = 128;
constexpr int ROAD_PALS = 512;

// Gear box (not in the arcade, which has a lever): L / H in the game's
// font, framed, at the lower left
enum Gear : uint8_t { GEAR_NONE, GEAR_LOW, GEAR_HIGH };
constexpr int GEAR_BOX = 12;
constexpr int GEAR_BOX_X = CROP_LEFT;   // native x
constexpr int GEAR_BOX_Y = VIS_TOP + VIS_LINES - GEAR_BOX;

// Render input, latched at line 240 (before the NVI)
struct VideoState {
  uint16_t spritePos[2 * SPRITES];   // sprite16[0x380..0x3ff]
  uint16_t spriteSize[2 * SPRITES];  // sprite16[0x780..0x7ff]
  uint8_t roadPal[ROAD_PALS];        // road16[0..0x1ff] & 15
  uint16_t roadX[ROAD_LINES];        // road16[0x380..0x3ff] & 0x3ff
  uint16_t hscroll, roadVscroll;
  bool chacl;
  Gear gear;
};

// ROM-derived tables (romconv games/polepos.py)
struct Roms {
  const uint16_t (*alpha)[8];         // 256 or 512 chars, 2bpp cells
  const uint16_t (*bg)[8];
  const uint32_t (*sprites16)[32];    // 16 rows of 2 words, 4bpp cells
  const uint32_t (*sprites32)[128];   // 32 rows of 4 words
  uint16_t sprites32Count;            // codes from here on are pen 0
  uint16_t charMask;                  // alpha and bg chars - 1 (shares the word above)
  const uint8_t *road;                // control, bits 1 (0x2000 each), bits 2 (0x1000)
  const uint8_t *scale;               // [row 0..63][sizey 0..63]
  const uint16_t *alphaColors;        // [half][color * 4 + pen]
  const uint16_t *bgColors;           // [color * 4 + pen]
  const uint16_t *spriteColors;       // [half][color * 16 + pen]
  const uint16_t *roadColors;         // [road palette * 64 + road value]
  const uint16_t *opaque;             // 64 alpha, then 64 sprite pen masks
  const uint16_t *vpos;               // vertical position modifier per screen line
};

class Renderer {
public:
  void attach(const Roms &r) { roms = r; }

  // char of a tile RAM word (MAME tile info): b0-7 and b14 as b8
  static uint16_t charCode(uint16_t tile) { return (tile & 0xff) | ((tile >> 6) & 0x100); }

  // per frame, before the strips: decodes the sprite list
  void prepare(const VideoState &v);

  // strip `row` (8 lines, OUT_WIDTH wide); alpha and view tile RAM are read live
  void render(uint16_t *strip, int row, const VideoState &v, const uint16_t *alphaRam,
              const uint16_t *viewRam) const;

private:
  struct Sprite {
    int16_t sx;               // native x, wraps at 0x400
    int16_t sy;               // first line, wraps at 0x200
    uint8_t sizex, sizey;     // zoom: 0 = 1:2 (each source pixel twice), 63 = 1:1/32
    const uint32_t *cells;    // nullptr: all pen 0
    uint8_t flip;             // source pixel index xor
    bool big;
    const uint16_t *colors;   // 16 pens
    uint16_t opaque;
  };

  void background(uint16_t *dst, int line, uint16_t hscroll, const uint16_t *viewRam) const;
  void road(uint16_t *dst, int line, const VideoState &v) const;
  void sprites(uint16_t *dst, int line) const;
  void alpha(uint16_t *strip, int row, bool chacl, const uint16_t *alphaRam) const;
  void gearBox(uint16_t *strip, int top, Gear gear) const;

  Roms roms = {};
  Sprite list[SPRITES] = {};
};

}  // namespace polepos_video

#endif
