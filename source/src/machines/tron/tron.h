#ifndef TRON_H
#define TRON_H

#include "../../emulation/blit.h"
#include "../mcr/mcr_board.h"
#include "tron_aim.h"
#include "tron_dipswitches.h"
#include "tron_logo.h"

// Tron (Bally Midway 1982), MAME midway/mcr.cpp: MCR 90010 CPU board (Z80
// at 2.496 MHz), 91399 video gen, Super Sound I/O board (mcr/mcr_board.h).
//
// The screen is 512x480 ROT90, but tiles are 8x8 doubled by the hardware,
// so galagino shows it at half resolution: native half-res (X 0-255,
// Y 0-239) -> panel row X + 16, column 239 - Y. Sprites (32x32) come
// downsampled to 16x16 from romconv.

// memory[] (mcr_board.h): NVRAM c000-c7ff, mirror 0x1800; sprites
// e000-e1ff, mirror 0x1600; video e800-efff, mirror 0x1000
class tron : public mcrBoard {
protected:
  // a game on the same board (shollow) passes its own ROMs
  tron(const FlashAsset<unsigned char, COMPRESSED> &mainBlob,
       const FlashAsset<unsigned char, COMPRESSED> &soundBlob,
       const FlashAsset<uint32_t[8], COMPRESSED> &tileBlob,
       const FlashAsset<uint32_t[32], COMPRESSED> &spriteBlob,
       const uint8_t *ssioGain);

  uint8_t read_input(uint8_t n) override;
  void update_controls() override;

  unsigned char ioRead(unsigned short Addr) override;
  void ioWrite(unsigned short Addr, unsigned char Value) override;

  Asset<unsigned char, COMPRESSED> tron_rom;
  Asset<unsigned char, COMPRESSED> tron_snd_rom;
  Asset<uint32_t[8], COMPRESSED> tron_tilemap;
  Asset<uint32_t[32], COMPRESSED> tron_spritemap;

public:
  tron();

  uint8_t machineType() override { return MCH_TRON; }
  const int renderWidth() override { return OUT_WIDTH; }
  const int renderBuffer() override { return OUT_WIDTH * 2 * 8; }

  void reset() override;
  void start() override;
  void prepare_frame(void) override;
  void render_row(short row) override;
  static const Logo &logo(void) { return tron_logo; }
#ifdef LED_PIN
  static const CRGB MENU_LEDS[NUM_LEDS];
  void gameLeds(CRGB *leds) override;
#endif

private:
  static const int OUT_WIDTH = 240;
  static const Layout LAYOUT;

  void render_tiles(const blit::Strip &strip, int tx);
  void render_sprites(int tx);

  TronAim aim;

  // strip buffers, video core only
  uint8_t cat[OUT_WIDTH];       // sprite color bank (tile category << 4) per column
  uint8_t orbuf[8][OUT_WIDTH];  // ORed sprite pens per strip row

  uint64_t blank_sprites = 0;   // bit n: sprite code n has no pixels

  // Cached: hot path reads these per access.
  const uint32_t (*tiles)[8] = nullptr;
  const uint32_t (*sprite_gfx)[32] = nullptr;  // 16 x 16 cells
};

#endif
