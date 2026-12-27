#ifndef JUMPBUG_H
#define JUMPBUG_H

#include "../galaxianboard/galaxian_board.h"
#include "../galaxianboard/galaxian_stars.h"
#include "../../emulation/ay8910.h"
#include "../../emulation/seqlock.h"

// Jump Bug (Hoei / Rock-Ola 1981, MAME galaxian/galaxian.cpp): Galaxian video
// with a graphics bank, one AY-3-8910 instead of the discrete sound.
//
// CPU (Z80 3.072 MHz):
//   0x0000-0x3fff  ROM
//   0x4000-0x47ff  RAM
//   0x4800-0x4bff  video RAM, again at 0x4c00
//   0x5000-0x50ff  object RAM, mirrored up to 0x57ff
//   0x5800 0x5900  AY data, address
//   0x6000 0x6800 0x7000  read: IN0, IN1, IN2
//   0x6002-0x6006  graphics bank
//   0x7001 0x7004  vblank NMI enable, stars enable
//   0x8000-0xa7ff  ROM
//   0xb000-0xbfff  protection
class jumpbug : public galaxianBoard {
public:
  jumpbug();

  uint8_t machineType() override { return MCH_JUMPBUG; }
  void renderAudio(int16_t *out, int n) override {
    Ay8910::renderBank(ay, out, n);
    audioClampAll(out, n, AUDIO_MAX);
  }
  void start() override;
  void run_frame() override;
  void prepare_frame() override;
  void render_row(short row) override;
  static const Logo &logo();

#ifdef LED_PIN
  static const CRGB MENU_LEDS[NUM_LEDS];
  void gameLeds(CRGB *leds) override;
#endif

protected:
  unsigned char ioRead(unsigned short addr) override;
  void ioWrite(unsigned short addr, unsigned char value) override;

private:
  Asset<unsigned char, COMPRESSED> jumpbug_rom;
  Asset<uint32_t[16], COMPRESSED> jumpbug_spritemap;
  Asset<unsigned short[8], COMPRESSED> jumpbug_tilemap;

  // in memory[]
  static const uint16_t RAM_OFS = 0x0000;
  static const uint16_t VRAM_OFS = 0x0800;
  static const uint16_t OBJRAM_OFS = 0x0c00;

  static const uint16_t SPRITE_OFS = 0x40;  // in object RAM
  static const uint16_t BULLET_OFS = 0x60;

  // first bullet line: MAME (255 - x) - 6, panel line = MAME x + 16
  static const int16_t BULLET_Y = 265;

  uint8_t portIn0() const;
  static uint8_t protection(uint16_t addr);

  GalaxianStars stars;
  Z80Map map;
  int32_t cycles = 0;  // left of the frame, negative: overshoot of the last

  uint8_t gfxBank[5] = {0};
  bool starsEnabled = false;
  uint16_t starScroll = 0;

  // Video input as of the vblank NMI (see seqlock.h)
  struct VideoState {
    uint8_t vram[0x400];
    uint8_t objram[0x80];  // scroll/color 0x00, sprites 0x40, bullets 0x60
    uint8_t gfxBank[5];
    bool starsEnabled;
    uint16_t starScroll;
  };
  Seqlock<VideoState> vblank;
  VideoState video = {};

  static const uint32_t AY_CLOCK = 1536000;
  static const uint8_t AY_GAIN = 14;  // one chip: twice the usual gain of two
  Ay8910 ay[1] = {Ay8910(AY_CLOCK, AY_GAIN)};
  uint8_t ayAddress = 0;
};

#endif
