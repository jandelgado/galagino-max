#ifndef CKONG_H
#define CKONG_H

#include "../mappedZ80.h"
#include "ckong_samples.h"
#include "../../emulation/ay8910.h"
#include "../../emulation/blit.h"
#include "../../emulation/seqlock.h"

// Crazy Kong (Kyoei / Falcon 1981, MAME nichibutsu/cclimber.cpp): Crazy
// Climber board, tiles with a scroll per row, 8 sprites and one big sprite
// of 16x16 tiles (Kong).
//
// CPU (Z80 3.072 MHz):
//   0x0000-0x4fff  ROM
//   0x6000-0x6bff  RAM
//   0x8000-0x83ff  RAM
//   0x8800-0x88ff  big sprite tiles, RAM up to 0x8bff
//   0x9000-0x93ff  video RAM, again at 0x9400
//   0x9800-0x981f  scroll, 0x9880-0x989f sprites, 0x98dc-0x98df big sprite
//   0x9c00-0x9fff  color RAM, 512 bytes: A5 is not connected
//   0xa000 0xa800 0xb000 0xb800  read: P1, P2, DIP, coin and start
//   0xa000 0xa004  write: vblank NMI enable, sample trigger
//   0xa800 0xb000  write: sample rate, volume
// I/O ports: 8 AY address, 9 AY write, 0x0c AY read; the AY's ports A and B
// hold the start and loop page of a sample.
//
// The game keeps both screen flips (0xa001, 0xa002) on: with MAME's ROT270
// that is the Galaxian panel layout, a native column is a panel row.
class ckong : public mappedZ80 {
public:
  ckong();

  uint8_t machineType() override { return MCH_CKONG; }
  void renderAudio(int16_t *out, int n) override;
  void start() override;
  void reset() override;
  void run_frame() override;
  void prepare_frame() override;
  void render_row(short row) override;
  static const Logo &logo();

  void outZ80(unsigned short port, unsigned char value) override;
  unsigned char inZ80(unsigned short port) override;

#ifdef LED_PIN
  static const CRGB MENU_LEDS[NUM_LEDS];
  void gameLeds(CRGB *leds) override;
#endif

protected:
  unsigned char ioRead(unsigned short addr) override;
  void ioWrite(unsigned short addr, unsigned char value) override;

private:
  Asset<unsigned char, COMPRESSED> ckong_rom;
  Asset<unsigned char, COMPRESSED> ckong_samples;
  Asset<unsigned short[8], COMPRESSED> ckong_tiles;
  Asset<unsigned short[32], COMPRESSED> ckong_sprites;
  Asset<unsigned short[8], COMPRESSED> ckong_big_tiles;

  // in memory[]
  static const uint16_t RAM_OFS = 0x0000;       // 0x6000-0x6bff
  static const uint16_t RAM2_OFS = 0x0c00;      // 0x8000-0x83ff
  static const uint16_t BIG_OFS = 0x1000;       // 0x8800-0x8bff
  static const uint16_t VRAM_OFS = 0x1400;      // 0x9000-0x93ff
  static const uint16_t OBJ_OFS = 0x1800;       // 0x9800-0x9bff
  static const uint16_t COLOR_OFS = 0x1c00;     // 0x9c00-0x9fff, A5 left out
  static const uint16_t RAM_END = 0x1e00;

  // in the 0x9800 page
  static const uint16_t SCROLL_OFS = 0x00;
  static const uint16_t SPRITE_OFS = 0x80;
  static const uint16_t BIG_CTRL_OFS = 0xdc;

  static const uint8_t SPRITES = 8;
  static const uint8_t SPRITE_BYTES = 4;

  // Video input as of the vblank NMI (see seqlock.h)
  struct VideoState {
    uint8_t vram[0x400];
    uint8_t color[0x200];
    uint8_t big[0x100];
    uint8_t scroll[32];
    uint8_t sprites[SPRITES * SPRITE_BYTES];
    uint8_t bigCtrl[4];  // priority, color and flip, y, x
  };

  // The big sprite on the panel: 128x128 pixels, wrapping at 256
  struct BigSprite {
    int16_t x, y;  // of the copy at the right / bottom
    uint8_t flip;  // SpriteFlip bits
    bool behind;   // the sprites are in front
  };

  // video and color RAM offset without A5
  static uint16_t colorOfs(uint16_t addr) { return (addr & 0x1f) | ((addr & 0x3c0) >> 1); }

  uint8_t portP1() const;
  uint8_t portSystem() const;
  void writeLatch(uint8_t bit, bool on);

  void drawTiles(const blit::Strip &strip, short row) const;
  void drawSprites(const blit::Strip &strip) const;
  void drawBig(const blit::Strip &strip) const;
  void drawBigAt(const blit::Strip &strip, int16_t x, int16_t y) const;

  Z80Map map;
  int32_t cycles = 0;  // left of the frame, negative: overshoot of the last

  Seqlock<VideoState> vblank;
  VideoState video = {};
  BigSprite big = {};

  static const uint32_t AY_CLOCK = 1536000;
  static const uint8_t AY_GAIN = 11;  // three voices at full level: 495 of 511
  Ay8910 ay{AY_CLOCK, AY_GAIN, Ay8910::LOG_VOLUME};
  uint8_t ayAddress = 0;
  CkongSamples samples;
};

#endif
