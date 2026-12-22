#ifndef TNK3_H
#define TNK3_H

#include "tnk3_logo.h"
#include "tnk3_arena_plan.h"
#include "../snk/snk_board.h"
#include "../../emulation/seqlock.h"

// SNK T.N.K III, MAME set tnk3b (Korean joystick bootleg: the stick also
// sets the rotary nibble, the tank fires where it faces). Board logic, text
// layer and sprite blit in snkBoard; one YM3526.
class tnk3 : public snkBoard {
protected:
  // ROM assets: flash or Arena block per layout in tnk3_arena_plan.h
  // (romconv), unpacked in the ctor
  tnk3_rom_a_asset tnk3_rom_a;
  tnk3_rom_b_asset tnk3_rom_b;
  tnk3_rom_snd_asset tnk3_rom_snd;
  tnk3_chars_asset tnk3_chars;
  tnk3_bg_asset tnk3_bg;
  tnk3_sp16_asset tnk3_sp16;
  tnk3_palette_asset tnk3_palette;
  tnk3_sprite_shadow_asset tnk3_sprite_shadow;
  tnk3_bg_shadow_asset tnk3_bg_shadow;
  // CPU A and B run most instructions; blitBgLine() reads the bg tiles for
  // every pixel row: in flash goes the sound ROM (its CPU idles most of the
  // time, the idle passes are skipped)
  static constexpr const char *ARENA_RAM[] = { "tnk3_rom_a", "tnk3_rom_b", "tnk3_bg" };
  static constexpr const char *ARENA_FLASH[] = { "tnk3_rom_snd" };

public:
  tnk3();
  uint8_t machineType() override { return MCH_TNK3; }
  bool useRowBlend() override { return true; }
  void reset() override;
  void start() override;
  void run_frame() override;
  void prepare_frame() override;
  void render_row(short row) override;
  static const Logo &logo() { return tnk3_logo; }
#ifdef LED_PIN
  static const CRGB MENU_LEDS[NUM_LEDS];
  void gameLeds(CRGB *leds) override;
#endif

protected:
  unsigned char ioRead(unsigned short Addr) override;
  void ioWrite(unsigned short Addr, unsigned char Value) override;

private:
  // memory[] layout
  static const uint16_t SPR_RAM = 0x0000;   // A $D000-$D7FF, B $C800: sprites + work
  static const uint16_t BG_RAM = 0x0800;    // A $D800-$F7FF, B $D000-$EFFF
  static const uint16_t TX_RAM = 0x2800;    // A, B $F800-$FFFF: text + work
  static const uint16_t B_RAM = 0x3000;     // B $F000-$F7FF
  static const uint16_t SOUND_RAM = 0x3800; // sound $8000-$87FF
  static const uint16_t RAM_END = 0x4000;
  static_assert(RAM_END <= RAMSIZE, "tnk3 RAM does not fit memory[]");

  static const uint8_t CHIPS = 1;
  static const uint8_t SPRITES = 50;
  static_assert(SPRITES <= MAX_SPRITES, "tnk3 sprites do not fit spr_list");

  // bg: 64 x 64 tiles of 8 x 8, the render reads a window of 37 tile
  // columns (288 + 7 px) by 28 tile rows (216 + 7 px)
  static const uint8_t BG_TILES = 64;
  static const uint8_t BG_WIN_COLS = 37;
  static const uint8_t BG_WIN_ROWS = 28;

  // cached Asset::data()
  const uint32_t (*bg_tiles)[8] = nullptr;
  const uint32_t (*sp16_gfx)[32] = nullptr;

  // latches written by CPU A
  uint16_t bg_x = 0, bg_y = 0;
  uint16_t sp_x = 0, sp_y = 0;
#ifdef LED_PIN
  volatile uint8_t led_cannon = 0; // frames left, set by the emulation core
#endif

  // render input as of the vblank IRQ (see seqlock.h): sprites, the bg
  // window from tile column bg_col0 / row bg_row0, text RAM, scroll
  struct VideoState {
    uint8_t spr[SPRITES][4];
    uint8_t bg[BG_WIN_COLS][BG_WIN_ROWS][2];
    uint8_t tx[TX_PAGE];
    uint8_t tx_edge[TX_EDGE_COLS][TX_ROWS];
    uint16_t bg_x, bg_y, sp_x, sp_y;
    uint8_t bg_col0, bg_row0;
  };
  Seqlock<VideoState> vblank;
  VideoState video = {};

  Ym3526Fm fm[CHIPS];
  Ym3526 ym[CHIPS] = {Ym3526(&fm[0])}; // after fm[], which it points into

  void latchVideo() override;
  const uint8_t *bgCell(int x, int ty) const;
  uint8_t bgIndex(int x, int u) const override;
  bool soundLoopIdle(uint16_t pc) const override;
  uint8_t soundRam(uint16_t Addr) const;
  bool channelsWait(uint16_t enabled, uint16_t timer, uint8_t channels) const;
  void blitBgLine(uint16_t *dst, int x);
  uint8_t rdA(uint16_t Addr);
  void wrA(uint16_t Addr, uint8_t Value);
  uint8_t rdSound(uint16_t Addr);
  void wrSound(uint16_t Addr, uint8_t Value);
};

#endif
