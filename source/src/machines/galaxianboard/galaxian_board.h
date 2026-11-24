#ifndef GALAXIAN_BOARD_H
#define GALAXIAN_BOARD_H

#include "../mappedZ80.h"
#include "../tileaddr.h"
#include "../../emulation/blit.h"

// Video of the Galaxian board family: galaxian, mooncresta, scramble,
// supercobra, turtles, amidar, frogger, anteater. A tile layer of 8x8 tiles
// with a scroll per row, 8 sprites of 16x16 and 8 bullets, all 2bpp in 8
// palettes of 4 colors. The machine keeps its memory map, sound, stars and
// background; it hands in the graphics and where its video RAM is (vblank
// snapshot or live RAM).
//
//   render_row(row):  background  stars    drawTiles  drawSprites  drawBullets
//                     machine     machine  board      board        board
class galaxianBoard : public mappedZ80 {
protected:
  // How a game stores the scroll of a tile row
  enum RowScroll : uint8_t {
    SCROLL_NONE,     // no scroll (turtles, amidar)
    SCROLL_PLAIN,    // pixels
    SCROLL_NIBBLES,  // pixels, nibbles swapped (frogger)
  };

  enum BulletStyle : uint8_t {
    SHELLS,  // 4 lines tall, white, the player's missile (bullet 7) yellow
    DOTS,    // 2 lines tall, yellow (scramble)
  };

  struct BoardVideo {
    const unsigned short (*tiles)[8];    // cells
    const uint32_t (*sprites)[16];       // 16 rows of 16 pixels
    const unsigned short (*colors)[4];   // palettes
    const uint8_t *vram;                 // tile codes, 32 x 32
    const uint8_t *attr;                 // per tile column: scroll, color
    const uint8_t *tileColor;            // palette of a tile color (COLOR_DIRECT: same)
    RowScroll scroll;
  };

  static const uint8_t COLOR_DIRECT[8];

  // in start(), after the assets are unpacked
  void setBoard(const BoardVideo &video) { board = video; }

  // mooncresta's tile bank: codes 0x80-0xbf read (code & 0x3f) | bank, 0 = off
  void setTileBank(uint16_t bank) { tileBank = bank; }

  blit::Strip rowStrip(short row) const;

  // prepare_frame(): sprites (8 slots of 4 bytes, MAME's galaxian layout) and
  // bullets (8 of 4 bytes, yBase - base[3] is the first panel line)
  void scanSprites(const uint8_t *ram);
  void scanBullets(const uint8_t *ram, int16_t yBase);

  // render_row(): the layers of a visible row (2 to 33)
  void drawTiles(short row);
  void drawSprites(short row);
  void drawBullets(short row, BulletStyle style);

private:
  void drawTile(const blit::Strip &strip, uint16_t addr, int x);
  uint8_t rowScroll(short row) const;

  BoardVideo board = {};
  uint16_t tileBank = 0;

  static const uint8_t BULLETS = 8;
  int16_t bullet_x[BULLETS], bullet_y[BULLETS];
  uint8_t bullet_active = 0;  // bit b: bullet b visible
};

#endif
