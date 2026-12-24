#ifndef BOSCONIAN_H
#define BOSCONIAN_H

#include "bosconian_logo.h"
#include "bosconian_arena_plan.h"
#include "../mappedZ80.h"
#include "../../emulation/namco06.h"
#include "../../emulation/namco50.h"
#include "../../emulation/namco51.h"
#include "../../emulation/seqlock.h"
#include "../../emulation/blit.h"
#include "../../emulation/namco52.h"
#include "../../emulation/namco54.h"
#include "../../emulation/namco_wsg.h"
#include "../namco54/namco54_program.h"

// Bosconian (Namco 1981), MAME namco/galaga.cpp (bosco_state), video
// namco/bosco.cpp. Galaga board family:
//
//   3x Z80 3.072 MHz, one memory map, own ROM at 0000-3fff each
//     main: 06xx_0 (7000 data / 7100 ctrl) -> 51xx (cs0, coins + stick),
//           50xx_1 (cs2, score), 54xx (cs3, noise); NMI from the 06xx
//     sub:  06xx_1 (9000 / 9100) -> 50xx_2 (cs0), 52xx (cs1, speech)
//     sub2: NMI at lines 64 and 192 while enabled
//   7800-7fff shared RAM, 8000-8fff video RAM (tiles, radar, sprites)
//   6800-6807 DIP read, 6800-681f WSG, 6820-6827 latch, 9800-9877 video regs
//   264 lines of 192 cycles; vblank IRQ (line 240) to main and sub, held
//   until the CPU clears its latch bit. CPUs interleaved every 4 lines.
//
// ROT0, native 288 x 224: playfield whole, radar below it (render).
class bosconian : public mappedZ80 {
private:
  bosconian_rom_cpu1_asset bosconian_rom_cpu1;
  bosconian_rom_cpu2_asset bosconian_rom_cpu2;
  bosconian_rom_cpu3_asset bosconian_rom_cpu3;
  bosconian_50xx_asset bosconian_50xx;
  bosconian_tiles_asset bosconian_tiles;
  bosconian_sprites_asset bosconian_sprites;
  bosconian_dots_asset bosconian_dots;
  bosconian_cmap_tiles_asset bosconian_cmap_tiles;
  bosconian_cmap_sprites_asset bosconian_cmap_sprites;
  bosconian_opaque_tiles_asset bosconian_opaque_tiles;
  bosconian_bullet_colors_asset bosconian_bullet_colors;
  bosconian_star_colors_asset bosconian_star_colors;
  bosconian_stars_asset bosconian_stars;
  Asset<unsigned char, PLAIN> bosconian_voice;

public:
  bosconian();
  uint8_t machineType() override { return MCH_BOSCONIAN; }
  void reset() override;
  void start() override;
  void run_frame() override;
  void prepare_frame() override;
  void render_row(short row) override;
  void renderAudio(int16_t *out, int n) override;
  static const Logo &logo() { return bosconian_logo; }

  // Panel: the playfield whole (native 224 x 224, lines 16..239) on strips
  // 0..27, the radar column rearranged into the band below (strips 28..35):
  // its text blocks 1:1, its map scaled 1:2.
  //
  //   panel x  16       80      96      160     176   208
  //   band     HI-SCORE  |      CONDITION |     map   |
  //            20000     |      [GREEN]   |     32x56 |
  //            1UP       |      lives     |           |
  //            20        |      ROUND  1  |           |
  static const int PF_W = 224;
#ifdef LED_PIN
  static const CRGB MENU_LEDS[NUM_LEDS];
  void gameLeds(CRGB *leds) override;
#endif

  // memory[] layout
  static const uint16_t SHARE_OFS = 0x0000;   // 7800-7fff
  static const uint16_t VRAM_OFS = 0x0800;    // 8000-8fff
  static const uint16_t RAM_END = 0x1800;
  static_assert(RAM_END <= RAMSIZE, "bosconian RAM exceeds memory[]");

protected:
  unsigned char ioRead(unsigned short Addr) override;
  void ioWrite(unsigned short Addr, unsigned char Value) override;

private:
  static const uint8_t CPUS = 3;
  static const uint8_t BUSES = 2;   // 06xx_0 on main, 06xx_1 on sub

  Z80Map maps[CPUS];
  int32_t debt[CPUS] = {};          // cycles run past the last slice
  bool irqLine[2] = {};             // vblank IRQ held, main / sub
  bool subsRunning = false;         // latch b3: sub, sub2, 50xx_1, 51xx, 54xx out of reset
  bool sub2Nmi = false;             // latch b2 low: sub2 NMI enabled
  uint16_t scanline = 0;

  Namco06Timer n06[BUSES] = {Namco06Timer(64), Namco06Timer(512)};
  uint8_t ctrl06[BUSES] = {};
  uint32_t busCycle[BUSES] = {};    // CPU cycles since power on, 06xx clock phase
  Namco50 n50[BUSES];               // 50xx_1 on main, 50xx_2 on sub
  Namco51 n51;

  // sound: 3 voice WSG (soundregs), 54xx noise (main 06xx cs3), 52xx
  // speech (sub 06xx cs1); renderAudio() on the audio core
  NamcoWsg wsg;
  Namco54 n54{namco54Program()};
  Namco52 n52;
#ifdef LED_PIN
  volatile uint8_t alarmFrames = 0;   // set by a 52xx command, LEDs flash
#endif

  void runCpu(uint8_t c, int32_t cycles);
  uint8_t idlePass(uint8_t c, const Z80 &z) const;
  int32_t skipSlots(Z80 &z, int32_t limit) const;
  void bus(uint8_t b, int32_t cycles, Z80 &z);
  void busEdges(uint8_t b, uint8_t edges, Z80 &z);
  uint8_t busRead(uint8_t b);
  void busWrite(uint8_t b, uint8_t v);
  void busCtrl(uint8_t b, uint8_t v);
  void latchWrite(uint8_t bit, bool on);
  void ports51(uint8_t port[4]) const;

  // video registers 9800-9877 (write only)
  static const uint8_t DOTS = 16;
  uint8_t radarAttr[DOTS] = {};
  uint8_t scrollX = 0, scrollY = 0;
  uint8_t starCtrl = 0;
  uint8_t videoLatch = 0;          // 9870-9877, a bit each
  bool starClr = true;             // until the first 9840 write: no stars

  // 05xx starfield: LFSR steps from the seed (romconv's star positions)
  bool starsOn = false;
  uint8_t starSet[2] = {};
  uint16_t starPre = 0, starPost = 0;
  uint16_t starPhase = 0;          // LFSR at the next frame's draw
  uint16_t starVisible = 0;        // LFSR at this frame's first visible pixel
  void starsVblankEnd();
  void starsDraw();

  // render input, latched at the vblank (bosco.cpp screen_update reads)
  static const uint8_t SPRITE_BYTES = 12;
  static const uint8_t RADAR_ROWS = 32, RADAR_COLS = 8;
  struct VideoState {
    uint8_t bg[0x400], bgAttr[0x400];                   // 32 x 32 tiles
    uint8_t radar[RADAR_ROWS][RADAR_COLS], radarAttr[RADAR_ROWS][RADAR_COLS];
    uint8_t spr[SPRITE_BYTES], spr2[SPRITE_BYTES];      // 6 sprites
    uint8_t dotX[DOTS], dotY[DOTS], dotAttr[DOTS];
    uint8_t scrollX, scrollY;
    bool starsOn;
    uint8_t starSet[2];
    uint16_t starVisible;
  };
  Seqlock<VideoState> vblank;
  VideoState video = {};
  void publishVideo();

  // render, from video (video core)
  static const uint8_t MAX_STARS = 128;
  struct Star {
    int16_t x, y;      // panel
    uint16_t color;
  };
  Star starList[MAX_STARS];
  uint8_t starCount = 0;
  uint8_t tilePens[256];           // per char: bit p set when pen p is used

  const unsigned short (*tiles)[8] = nullptr;
  const unsigned short (*spriteGfx)[32] = nullptr;
  const unsigned char (*dots)[16] = nullptr;
  const unsigned short (*cmapTiles)[4] = nullptr;
  const unsigned short (*cmapSprites)[4] = nullptr;
  const unsigned short *opaque = nullptr;
  const unsigned short *bulletColors = nullptr;
  const unsigned short *starColors = nullptr;
  const uint32_t *stars = nullptr;

  void listStars();
  void drawStars(blit::Strip &s, int ny0) const;
  void drawSprites(blit::Strip &s) const;
  void drawBg(blit::Strip &s, int ny0) const;
  void drawHud(blit::Strip &s, int band) const;
  void drawMap(blit::Strip &s) const;
  void drawDots(blit::Strip &s, bool radar) const;

  // Arena allocations besides the assets (literals: romconv parses this
  // line): the 54xx program (member init)
  static constexpr uint32_t ARENA_EXTRA[] = { 1024 };
  static_assert(arenaExtrasKey(ARENA_EXTRA, sizeof(ARENA_EXTRA) / sizeof(uint32_t), false) ==
                bosconian_arena_extras_key, "ARENA_EXTRA changed: rerun romconv");
};

#endif
