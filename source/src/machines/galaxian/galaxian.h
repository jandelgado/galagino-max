#ifndef GALAXIAN_H
#define GALAXIAN_H

#include "galaxian_logo.h"
#include "galaxian_dipswitches.h"
#include "../galaxianboard/galaxian_board.h"
#include "../galaxianboard/galaxian_stars.h"
#include "galaxian_sound.h"
#include "../../emulation/seqlock.h"

class galaxian : public galaxianBoard
{
protected:
  // ROM assets, unpacked into the Arena on first data()
  Asset<unsigned char, COMPRESSED> galaxian_rom;
  Asset<uint32_t[16], COMPRESSED> galaxian_spritemap;
  Asset<unsigned short[8], COMPRESSED> galaxian_tilemap;
public:
  galaxian();

  uint8_t machineType() override { return MCH_GALAXIAN; }
  void renderAudio(int16_t *out, int n) override { sound.render(soundregs, out, n); }
  void start(void) override;

  void run_frame(void) override;
  void prepare_frame(void) override;
  void render_row(short row) override;
  static const Logo &logo(void);

#ifdef LED_PIN
  static const CRGB MENU_LEDS[NUM_LEDS];
  void gameLeds(CRGB *leds) override;
#endif

protected:
  unsigned char ioRead(unsigned short Addr) override;
  void ioWrite(unsigned short Addr, unsigned char Value) override;
  unsigned char ioFetch(unsigned short Addr) override { return 0xff; }  // no opcode outside the ROM

private:
  // first bullet line: MAME (255 - x) - 4, panel line = MAME x + 16
  static const int16_t BULLET_Y = 267;

  GalaxianStars stars;
  uint16_t star_scroll_offset = 0;   // run_frame() scrolls +1 each frame
  bool stars_enabled = false;

  Z80Map map;

  // Tiles, object RAM (scroll/color attributes, sprites, bullets) and the
  // stars enable/scroll as of the vblank NMI, handed to the video core via Seqlock
  // (see seqlock.h). prepare_frame()/render read video.*, never live RAM.
  // Tile RAM is included: per-row scroll moves the alien formation, a
  // snapshot scroll against live tiles would mix two frames.
  static const uint16_t VRAM_BASE = 0x0800;    // HW 0x5000
  static const uint16_t OBJRAM_BASE = 0x0C00;  // HW 0x5800
  static const uint16_t SPRITE_OFS = 0x40;
  static const uint16_t BULLET_OFS = 0x60;
  struct VideoState {
    unsigned char vram[0x400];
    unsigned char objram[0x80];  // attr 0x00-0x3F, sprites 0x40, bullets 0x60
    unsigned char stars_enabled;
    uint16_t star_scroll_offset;
  };
  Seqlock<VideoState> vblank;
  VideoState video = {};

private:
  GalaxianSound sound;
};

#endif
