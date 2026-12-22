#ifndef ASO_H
#define ASO_H

#include "aso_logo.h"
#include "aso_arena_plan.h"
#include "../snk/snk_board.h"
#include "../../emulation/seqlock.h"

// SNK ASO - Armored Scrum Object, MAME set aso. Board logic, text layer
// and sprite blit in snkBoard; one YM3526. FIRE presses the air shot and
// the ground missile together, the action key is button 3 (armor).
class aso : public snkBoard {
protected:
  // ROM assets: flash or Arena block per layout in aso_arena_plan.h
  // (romconv), unpacked in the ctor
  aso_rom_a_asset aso_rom_a;
  aso_rom_b_asset aso_rom_b;
  aso_rom_snd_asset aso_rom_snd;
  aso_chars_asset aso_chars;
  aso_bg_asset aso_bg;
  aso_palette_asset aso_palette;
  aso_sprite_shadow_asset aso_sprite_shadow;
  aso_bg_shadow_asset aso_bg_shadow;
  // larger than any Arena block: flash, read per visible line
  Asset<uint32_t[32], PLAIN> aso_sp16;
  // CPU A and B run most instructions; blitBgLine() reads the bg tiles for
  // every pixel row: in flash goes the sound ROM
  static constexpr const char *ARENA_RAM[] = { "aso_rom_a", "aso_rom_b", "aso_bg" };
  static constexpr const char *ARENA_FLASH[] = { "aso_rom_snd" };

public:
  aso();
  uint8_t machineType() override { return MCH_ASO; }
  bool useRowBlend() override { return true; }
  void reset() override;
  void start() override;
  void run_frame() override;
  void prepare_frame() override;
  void render_row(short row) override;
  static const Logo &logo() { return aso_logo; }
#ifdef LED_PIN
  static const CRGB MENU_LEDS[NUM_LEDS];
  void gameLeds(CRGB *leds) override;
#endif

protected:
  unsigned char ioRead(unsigned short Addr) override;
  void ioWrite(unsigned short Addr, unsigned char Value) override;

private:
  // memory[] layout: CPU A $D800-$FFFF and CPU B $C800-$E7FF map 1:1
  static const uint16_t SHARED = 0x0000;    // A $D800, B $C800
  static const uint16_t SPR_RAM = 0x0800;   // A $E000, B $D000: sprites + work
  static const uint16_t BG_RAM = 0x1000;    // A $E800-$F7FF, B $D800-$E7FF
  static const uint16_t TX_RAM = 0x2000;    // A, B $F800-$FFFF: text + work
  static const uint16_t SOUND_RAM = 0x2800; // sound $C000-$C7FF
  static const uint16_t RAM_END = 0x3000;
  static_assert(RAM_END <= RAMSIZE, "aso RAM does not fit memory[]");

  static const uint8_t CHIPS = 1;
  static const uint8_t SPRITES = 50;
  static_assert(SPRITES <= MAX_SPRITES, "aso sprites do not fit spr_list");

  // bg: 64 x 64 tiles of 8 x 8, one byte each; the render reads a window of
  // 37 tile columns (288 + 7 px) by 28 tile rows (216 + 7 px)
  static const uint8_t BG_TILES = 64;
  static const uint8_t BG_WIN_COLS = 37;
  static const uint8_t BG_WIN_ROWS = 28;

  // IN1 (active low): stick b0-3, buttons
  static uint8_t readControls(unsigned keys);

  // cached Asset::data()
  const uint32_t (*bg_tiles)[8] = nullptr;
  const uint32_t (*sp16_gfx)[32] = nullptr;

  // latches written by CPU A
  uint16_t bg_x = 0, bg_y = 0;
  uint16_t sp_x = 0, sp_y = 0;
  uint8_t bg_bank = 0; // $CF00: b5-4 tile bank, b3-0 palette ^ 8
#ifdef LED_PIN
  volatile uint8_t led_flash = 0; // frames left, set by the emulation core
#endif

  // render input as of the vblank IRQ (see seqlock.h): sprites, the bg
  // window from tile column bg_col0 / row bg_row0, text RAM, scroll, bank
  struct VideoState {
    uint8_t spr[SPRITES][4];
    uint8_t bg[BG_WIN_COLS][BG_WIN_ROWS];
    uint8_t tx[TX_PAGE];
    uint8_t tx_edge[TX_EDGE_COLS][TX_ROWS];
    uint16_t bg_x, bg_y, sp_x, sp_y;
    uint8_t bg_bank;
    uint8_t bg_col0, bg_row0;
  };
  Seqlock<VideoState> vblank;
  VideoState video = {};

  Ym3526Fm fm[CHIPS];
  Ym3526 ym[CHIPS] = {Ym3526(&fm[0])}; // after fm[], which it points into

  void latchVideo() override;
  uint8_t bgCell(int x, int ty) const;
  uint8_t bgIndex(int x, int u) const override;
  void blitBgLine(uint16_t *dst, int x);
  uint8_t rdA(uint16_t Addr);
  void wrA(uint16_t Addr, uint8_t Value);
  uint8_t rdSound(uint16_t Addr);
  void wrSound(uint16_t Addr, uint8_t Value);
};

#endif
