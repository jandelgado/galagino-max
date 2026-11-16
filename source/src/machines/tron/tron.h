#ifndef TRON_H
#define TRON_H

#include "../mappedZ80.h"
#include "../../emulation/blit.h"
#include "../../emulation/seqlock.h"
#include "../../emulation/z80ctc.h"
#include "../mcr/mcr_ssio.h"
#include "tron_aim.h"
#include "tron_dipswitches.h"
#include "tron_logo.h"

// Tron (Bally Midway 1982), MAME midway/mcr.cpp: MCR 90010 CPU board (Z80
// at 2.496 MHz, IM 2 interrupts from a Z80 CTC), 91399 video gen, Super
// Sound I/O board (mcr/mcr_ssio.h).
//
// The screen is 512x480 ROT90, but tiles are 8x8 doubled by the hardware,
// so galagino shows it at half resolution: native half-res (X 0-255,
// Y 0-239) -> panel row X + 16, column 239 - Y. Sprites (32x32) come
// downsampled to 16x16 from romconv.

// memory[] offsets
#define TRON_MEM_NVRAM   0x0000  // c000-c7ff, mirror 0x1800
#define TRON_MEM_SPRITES 0x0800  // e000-e1ff, mirror 0x1600
#define TRON_MEM_VIDEO   0x0a00  // e800-efff, mirror 0x1000
#define TRON_MEM_SSIO    0x1200  // SSIO 8000-83ff
#define TRON_MEM_END     (TRON_MEM_SSIO + McrSsio::RAM_SIZE)
static_assert(TRON_MEM_END <= RAMSIZE, "tron RAM does not fit");

class tron : public mappedZ80 {
protected:
  // a game on the same board (shollow) passes its own ROMs
  tron(const FlashAsset<unsigned char, COMPRESSED> &mainBlob,
       const FlashAsset<unsigned char, COMPRESSED> &soundBlob,
       const FlashAsset<uint32_t[8], COMPRESSED> &tileBlob,
       const FlashAsset<uint32_t[32], COMPRESSED> &spriteBlob,
       const uint8_t *ssioGain);

  // SSIO input ports 0-4 and per-frame control state (tron: aim dial)
  virtual uint8_t read_input(uint8_t n);
  virtual void update_controls();

  uint8_t led_flash = 0;  // frames left, set by a new sound command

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

  unsigned char inZ80(unsigned short Port) override;
  void outZ80(unsigned short Port, unsigned char Value) override;

  void reset() override;
  void start() override;
  void run_frame(void) override;
  void prepare_frame(void) override;
  void render_row(short row) override;
  void renderAudio(int16_t *out, int n) override;
  static const Logo &logo(void) { return tron_logo; }
#ifdef LED_PIN
  static const CRGB MENU_LEDS[NUM_LEDS];
  void gameLeds(CRGB *leds) override;
#endif

private:
  static const int OUT_WIDTH = 240;
  static const int TILE_COLS = 32;  // native X / 8
  static const int TILE_ROWS = 30;  // native Y / 8
  static const int TILE_BYTES = TILE_COLS * TILE_ROWS * 2;
  static const int SPRITE_COUNT = 128;
  static const int SPRITE_BYTES = SPRITE_COUNT * 4;
  static const int COLORS = 64;

  // Render input, latched where MAME draws the 30 Hz frame (see seqlock.h).
  struct VideoState {
    uint8_t tiles[TILE_BYTES];
    uint8_t sprites[SPRITE_BYTES];
    uint16_t pal[COLORS];  // RGB565, byte swapped
  };
  Seqlock<VideoState> vblank;
  VideoState video;  // render copy, video core only

  void publish_video();
  void render_tiles(const blit::Strip &strip, int tx);
  void render_sprites(int tx);

  Z80Ctc ctc;
  McrSsio ssio;
  Z80Map maps[2];  // main, sound CPU
  TronAim aim;
  uint16_t palette9[COLORS] = {};  // 9 bit xRBG from video RAM writes
  bool odd_field = false;
  uint8_t last_command = 0;
  int main_debt = 0;

  // strip buffers, video core only
  uint8_t cat[OUT_WIDTH];       // sprite color bank (tile category << 4) per column
  uint8_t orbuf[8][OUT_WIDTH];  // ORed sprite pens per strip row

  uint64_t blank_sprites = 0;   // bit n: sprite code n has no pixels

  // Cached: hot path reads these per access.
  const unsigned char *main_rom = nullptr;
  const unsigned char *sound_rom = nullptr;
  const uint8_t *ssio_gain = nullptr;
  const uint32_t (*tiles)[8] = nullptr;
  const uint32_t (*sprite_gfx)[32] = nullptr;  // 16 x 16 cells
};

#endif
