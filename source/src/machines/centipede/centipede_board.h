#ifndef CENTIPEDE_BOARD_H
#define CENTIPEDE_BOARD_H

#include "../../cpus/m6502/m6502.h"
#include "../../emulation/mem_map.h"
#include "../machineBase.h"
#include "../../emulation/blit.h"
#include "../../emulation/seqlock.h"
#include "../../emulation/er2055.h"

// Atari Centipede board (MAME atari/centiped.cpp): one M6502 at 12.096
// MHz / 8, 256x240 screen, a 32 x 30 tile playfield and 16 sprites (8 x 16
// native) from 1 KB of video RAM, colors from palette RAM. Centipede and
// Millipede supply the memory map, the inputs and the POKEYs; the board
// runs the CPU per frame and draws the screen and the LEDs, as the game's
// Layout says.
//
// ROT270 onto the panel, 256 native columns centered in 288 lines:
//   native x (0..255) -> panel line 255 - x + TOP_BORDER
//   native y (0..239) -> panel column y
class centipedeBoard : public machineBase {
public:
  void run_frame() override;
  void prepare_frame() override;
  void render_row(short row) override;
  const int renderWidth() override { return WIDTH; }
  const int renderBuffer() override { return WIDTH * 2 * 8; }
#ifdef LED_PIN
  void gameLeds(CRGB *leds) override;
#endif

protected:
  typedef void (*RgbFn)(uint8_t d, uint8_t &r, uint8_t &g, uint8_t &b);

  // per game constants
  struct Layout {
    uint16_t video_ram;           // memory[] offset of playfield + sprites
    uint8_t palette_bytes;        // palette RAM
    RgbFn rgb;                    // palette RAM byte -> color
    uint8_t tile_pal, sprite_pal; // palette RAM of color bank 0
    uint8_t banks;                // color banks of tiles and sprites
    uint8_t tile_codes;           // code mask of a playfield byte
    uint8_t tile_flip_rows, tile_flip_pixels, sprite_flip_rows; // attribute bits, 0: none
    uint8_t pokeys;
#ifdef LED_PIN
    // sprite codes of the LED effects, traced from sprite RAM in attract and play
    uint8_t segment_end, player, spider_first, spider_last;
    const CRGB *menu_leds;
#endif
  };

  static const uint16_t SPRITE_OFS = 0x03c0; // within the video RAM
  static const int VBLANK_LINE = 240;

  centipedeBoard(const Layout &layout, const uint8_t *palette_src);
  void resetBoard();
  uint32_t cpu_clock() const { return total_cycles + frame_cycles; }

  m6502_t m_cpu;
  MemMap map; // RAM and ROM pages of m_cpu
  const unsigned char *rom = nullptr;
  const uint16_t (*tiles)[8] = nullptr;    // cells, 8 x 8
  const uint16_t (*sprites)[16] = nullptr; // cells, 16 x 8 on the panel
  uint32_t frame_cycles = 0; // cycles run in the current frame
  uint32_t total_cycles = 0; // cycles of all finished frames (POKEY clock)
  bool in_vblank = false;
  bool start_lamp = false;   // outlatch 3, START1 lamp: off in attract, blinks with credits
  uint8_t coin_leds = 0;     // frames left of coin LED flash, set by outlatch 0-2
  Er2055 earom;              // high score EAROM

private:
  static const uint32_t CYCLES_PER_FRAME = 25200; // 1.512 MHz / 60 Hz
  static const int LINES = 263;
  static const int WIDTH = 240;

  void run_until(uint32_t cycle);
  void drawTiles(const blit::Strip &strip);

  const Layout &layout;
  const uint8_t *palette_src;     // the game's palette RAM
  uint8_t led_frame = 0;          // gameLeds() animation counter
  uint8_t worm_pal;               // palette entry of the last seen worm body

  // video RAM and palette as of the line 240 vblank IRQ, see seqlock.h
  struct VideoState {
    uint8_t ram[0x400];
    uint8_t palette[32];
  };
  Seqlock<VideoState> vblank;
  VideoState video = {};

  // per frame render state built by prepare_frame()
  struct Sprite {
    int16_t x, y;      // panel column and line of the top left pixel
    uint8_t code, flip;
    uint8_t opaque;    // bit p set = pen p drawn
    uint16_t color[4];
  };
  Sprite spr[16];
  uint16_t colors[32]; // video.palette as RGB565
};

#endif
