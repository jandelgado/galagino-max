#ifndef GUNSMOKE_H
#define GUNSMOKE_H

#include "gunsmoke_logo.h"
#include "gunsmoke_arena_plan.h"
#include "../mappedZ80.h"
#include "../../emulation/ym2203.h"
#include "../../emulation/blit.h"
#include "../../emulation/seqlock.h"
#include "../../emulation/ym2203fm.h"

// Capcom Gun.Smoke (MAME gunsmoke, World GSE_03). Main Z80 3 MHz with 4
// banked ROM pages, sound Z80 3 MHz with two YM2203: FM through Ym2203Fm,
// SSG through the AY renderer. Video: one 32x32 tile layer scrolling along
// native x, 128 sprites, 8x8 text.
//
// ROT270 onto the 224 x 288 panel (rows 16..271 visible, like 1943):
//   native visible x' (0..255) -> panel row  16 + 255 - x'
//   native visible y' (0..223) -> panel column y'
class gunsmoke : public mappedZ80 {
private:
  // ROM assets: flash or Arena block per layout in gunsmoke_arena_plan.h
  // (romconv), unpacked in the ctor. The main ROM comes as three chunks
  // (fixed 0000-7fff, pages 0-1, pages 2-3) so a chunk can take a block.
  gunsmoke_tilemap_asset gunsmoke_tilemap;
  gunsmoke_chars_asset gunsmoke_chars;
  gunsmoke_cmap_chars_asset gunsmoke_cmap_chars;
  gunsmoke_cmap_bg_asset gunsmoke_cmap_bg;
  gunsmoke_cmap_sprites_asset gunsmoke_cmap_sprites;
  gunsmoke_pen_masks_asset gunsmoke_pen_masks;
  gunsmoke_rom_fixed_asset gunsmoke_rom_fixed;
  gunsmoke_rom_p01_asset gunsmoke_rom_p01;
  gunsmoke_rom_p23_asset gunsmoke_rom_p23;
  gunsmoke_sound_asset gunsmoke_sound;
  // larger than any Arena block: flash, read per visible line
  Asset<uint32_t[128], PLAIN> gunsmoke_bg;
  Asset<uint32_t[32], PLAIN> gunsmoke_sprites;

public:
  gunsmoke();
  uint8_t machineType() override { return MCH_GUNSMOKE; }
  bool useRowBlend() override { return true; }
  void renderAudio(int16_t *out, int n) override;
  void reset() override;
  void start() override;
  void run_frame() override;
  void prepare_frame() override;
  void render_row(short row) override;
  static const Logo &logo() { return gunsmoke_logo; }
#ifdef LED_PIN
  static const CRGB MENU_LEDS[NUM_LEDS];
  void gameLeds(CRGB *leds) override;
#endif

protected:
  unsigned char ioRead(unsigned short Addr) override;
  void ioWrite(unsigned short Addr, unsigned char Value) override;

private:
  // memory[] layout
  static const uint16_t RAM = 0x0000;        // $E000-$EFFF work RAM
  static const uint16_t SPRITE_RAM = 0x1000; // $F000-$FFFF, 128 x 32 bytes
  static const uint16_t FG_CODE = 0x2000;    // $D000-$D3FF
  static const uint16_t FG_ATTR = 0x2400;    // $D400-$D7FF
  static const uint16_t SOUND_RAM = 0x2800;  // sound CPU $C000-$C7FF
  static const uint16_t RAM_END = 0x3000;
  static_assert(RAM_END <= RAMSIZE, "gunsmoke RAM does not fit memory[]");

  static const uint8_t SPRITES = 128;
  static const int WIDTH = 224;
  static const short FIRST_ROW = 2; // panel rows 2..33 show the game
  static const short LAST_ROW = 34;
  static const int LINE_WORDS = WIDTH / 32; // 1 bit per pixel of a line

  // cached Asset::data(); rom_page[bank] = start of the 16 KB page at 8000
  static const uint8_t ROM_PAGES = 4;
  const unsigned char *rom_fixed = nullptr;
  const unsigned char *rom_page[ROM_PAGES] = {};
  Z80Map maps[2];  // main, sound CPU
  const unsigned char *sound_rom = nullptr;
  const unsigned char *tilemap = nullptr;
  const uint32_t (*bg_tiles)[128] = nullptr;
  const uint32_t (*sprite_gfx)[32] = nullptr;
  const unsigned short (*chars)[8] = nullptr;
  const unsigned short (*cmap_chars)[4] = nullptr;
  const unsigned short (*cmap_bg)[16] = nullptr;
  const unsigned short (*cmap_sprites)[16] = nullptr;
  const unsigned short *char_clear = nullptr; // per char color: transparent pens
  uint32_t blank_chars[1024 / 32] = {};       // bit set: every pixel is pen 0

  // main CPU latches
  uint8_t c804 = 0;     // bank, chars on
  uint8_t d806 = 0;     // sprite bank 3 offset, bg and sprites on
  uint8_t scroll[3] = {}; // $D800-$D802
  uint8_t sound_latch = 0;
  bool irq_pending = false; // vblank IRQ held until the main CPU enables
#ifdef LED_PIN
  static const uint8_t LED_FLASH_FRAMES = 60;
  volatile uint8_t led_flash = 0; // set by the emulation core
#endif

  // sprite RAM bytes 0-3, scroll and latches as of the vblank IRQ (see
  // seqlock.h); fg text RAM stays live (not scrolled)
  struct VideoState {
    uint8_t sprites[SPRITES][4];
    uint16_t scroll_x;
    uint8_t scroll_y;
    uint8_t c804, d806;
  };
  Seqlock<VideoState> vblank;
  VideoState video = {};

  // prepare_frame(): sprites inside the visible area, MAME order (first wins)
  uint8_t spr_list[SPRITES];
  uint8_t spr_count = 0;

  // per strip line: sprite pixel claimed, 1 bit per column
  uint32_t drawn[8][LINE_WORDS];

  unsigned char rdSound(unsigned short Addr);
  void wrSound(unsigned short Addr, unsigned char Value);
  unsigned char rdInput(unsigned short Addr);
  void mapBank();
  void runSound();
  void latchVideo();
  void renderFm(int16_t *out, int n);
  static int vxOfLine(int p) { return 255 - (p - 8 * FIRST_ROW); }  // native column
  void drawBg(const blit::Strip &strip);
  void drawBgColumn(const blit::Strip &strip, int col, int y);
  static uint8_t tileFlip(uint8_t attr);
  void drawSprites(const blit::Strip &strip);
  void drawChar(const blit::Strip &strip, int col);

  static const uint32_t YM_CLOCK = 1500000;
  static const uint8_t AY_GAIN = 5;
  Ym2203Fm fm[2];
  // after fm[2], which it points into
  Ym2203 ym[2] = {Ym2203(YM_CLOCK, AY_GAIN, &fm[0], Ay8910::LOG_VOLUME),
                  Ym2203(YM_CLOCK, AY_GAIN, &fm[1], Ay8910::LOG_VOLUME)};
};

#endif
