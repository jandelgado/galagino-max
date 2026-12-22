#ifndef VANGRD2_H
#define VANGRD2_H

#include "vangrd2_logo.h"
#include "vangrd2_arena_plan.h"
#include "../snk/snk_board.h"
#include "../../emulation/ay8910.h"
#include "../../emulation/snkwave.h"
#include "../../emulation/seqlock.h"

// SNK Vanguard II (MAME snk/snk.cpp, marvins board with madcrash maps).
// Board logic, text layer and sprite blit in snkBoard. Its own video: a
// bg, a transparent fg between two sprite groups (split point register).
// Its own sound board: the sound Z80 takes IRQ0 per command and a 244 Hz
// NMI, and drives two AY-3-8910 and the SNK Wave chip.
class vangrd2 : public snkBoard {
protected:
  // ROM assets: flash or Arena block per layout in vangrd2_arena_plan.h
  // (romconv), unpacked in the ctor
  vangrd2_rom_a_asset vangrd2_rom_a;
  vangrd2_rom_b_asset vangrd2_rom_b;
  vangrd2_rom_snd_asset vangrd2_rom_snd;
  vangrd2_chars_asset vangrd2_chars;
  vangrd2_fg_asset vangrd2_fg;
  vangrd2_bg_asset vangrd2_bg;
  vangrd2_sp16_asset vangrd2_sp16;
  vangrd2_palette_asset vangrd2_palette;
  vangrd2_sprite_shadow_asset vangrd2_sprite_shadow;
  vangrd2_bg_shadow_asset vangrd2_bg_shadow;
  // CPU A and B run most instructions; the bg and fg tiles are read for
  // every pixel row: in flash goes the sound ROM (its CPU idles most of the time)
  static constexpr const char *ARENA_RAM[] = { "vangrd2_rom_a", "vangrd2_rom_b", "vangrd2_bg", "vangrd2_fg" };
  static constexpr const char *ARENA_FLASH[] = { "vangrd2_rom_snd" };

public:
  vangrd2();
  uint8_t machineType() override { return MCH_VANGRD2; }
  bool useRowBlend() override { return true; }
  void reset() override;
  void start() override;
  void run_frame() override;
  void prepare_frame() override;
  void render_row(short row) override;
  void renderAudio(int16_t *out, int n) override;
  static const Logo &logo() { return vangrd2_logo; }
#ifdef LED_PIN
  static const CRGB MENU_LEDS[NUM_LEDS];
  void gameLeds(CRGB *leds) override;
#endif

protected:
  unsigned char ioRead(unsigned short Addr) override;
  void ioWrite(unsigned short Addr, unsigned char Value) override;

private:
  // memory[] layout (CPU A / CPU B address)
  static const uint16_t SPR_RAM = 0x0000;   // A $C000, B $E000: sprites + work
  static const uint16_t BG_RAM = 0x0800;    // A $D000, B $F000
  static const uint16_t SHARE3 = 0x1000;    // A $D800, B $F800
  static const uint16_t FG_RAM = 0x1800;    // A $E000, B $C000
  static const uint16_t SHARE5 = 0x2000;    // A $E800, B $C800
  static const uint16_t TX_RAM = 0x2800;    // A $F000, B $D000: text + work
  static const uint16_t SOUND_RAM = 0x3000; // sound $E000-$E7FF
  static const uint16_t RAM_END = 0x3800;
  static_assert(RAM_END <= RAMSIZE, "vangrd2 RAM does not fit memory[]");

  static const uint8_t SPRITES = 25;
  static_assert(SPRITES <= MAX_SPRITES, "vangrd2 sprites do not fit spr_list");

  // bg, fg: 64 x 32 tiles of 8 x 8, 1 byte each; the render reads a window
  // of 37 tile columns (288 + 7 px) by 28 tile rows (216 + 7 px)
  static const uint8_t MAP_COLS = 64;
  static const uint8_t MAP_ROWS = 32;
  static const uint8_t WIN_COLS = 37;
  static const uint8_t WIN_ROWS = 28;

  static const uint8_t AY_CHIPS = 2;
  static const uint8_t AY_INC = 10;  // 2 MHz / 8 / 24 kHz
  // MAME mix: AY 0.35 each, wave 0.30. 2 chips x 3 voices x 15 x 4 = 360
  // plus the wave 360 * 0.30 / 0.70 = 154: at most AUDIO_MAX
  static const uint8_t AY_GAIN = 4;
  static const int16_t WAVE_PEAK = 154;
  static_assert(AY_CHIPS * Ay8910::REG_COUNT <= sizeof(soundregs), "AY registers do not fit soundregs");

  static uint8_t readIn1(unsigned keys);

  // a scrolled tile layer: map window from tile column col0 / row row0
  struct Layer {
    uint8_t map[WIN_COLS][WIN_ROWS];
    uint16_t x;  // scroll, 9 bit
    uint8_t y;   // scroll, 8 bit
    uint8_t col0, row0;
    uint8_t pal; // palette offset of the layer
  };

  // cached Asset::data()
  const uint32_t (*bg_tiles)[8] = nullptr;
  const uint32_t (*fg_tiles)[8] = nullptr;
  const uint32_t (*sp16_gfx)[32] = nullptr;
  uint32_t blank_fg[256 / 32] = {}; // bit set: every fg pen transparent

  // latches written by CPU A and B (MAME madcrash maps)
  uint16_t bg_x = 0, fg_x = 0, sp_x = 0;
  uint8_t bg_y = 0, fg_y = 0, sp_y = 0;
  uint8_t split = 0;    // sprite split point: sprites [0, split / 4) under fg
  uint8_t pal_bank = 0; // b6-4 bg, b2-0 fg palette offset / 16
#ifdef LED_PIN
  volatile uint8_t led_boom = 0; // frames left, set by the emulation core
#endif

  // sound board (emulation core): AY registers in machineBase::soundregs,
  // the address latch of each chip, NMI line (244 Hz timer, acked by a
  // read), cycles towards the next tick (in units of 1 / 244 cycle)
  uint8_t ay_addr[AY_CHIPS] = {};
  bool snd_nmi_line = false;
  uint32_t snd_tick = 0;
  int32_t snd_budget = 0;
  Ay8910 ay[AY_CHIPS] = {Ay8910(AY_INC, AY_GAIN), Ay8910(AY_INC, AY_GAIN)};
  SnkWave wave = SnkWave(WAVE_PEAK);

  // render input as of the vblank IRQ (see seqlock.h)
  struct VideoState {
    uint8_t spr[SPRITES][4];
    Layer bg, fg;
    uint8_t tx[TX_PAGE];
    uint8_t tx_edge[TX_EDGE_COLS][TX_ROWS];
    uint16_t sp_x;
    uint8_t sp_y;
    uint8_t split;
  };
  Seqlock<VideoState> vblank;
  VideoState video = {};
  uint8_t spr_under = 0;   // spr_list[0, spr_under): sprites under fg
  bool fg_drawn = false;   // render: the strip's fg is drawn (bgIndex)

  void latchVideo() override;
  void runSound(int32_t cycles) override;
  int32_t soundScan(Z80 &z);
  uint8_t bgIndex(int x, int u) const override;
  void latchLayer(Layer &l, uint16_t ram, uint16_t x, uint8_t y, uint8_t pal) const;
  void blitBgLine(uint16_t *dst, int x);
  void blitFgLine(int l, int x);
  uint8_t rdA(uint16_t Addr);
  void wrA(uint16_t Addr, uint8_t Value);
  void wrVideo(uint8_t reg, uint8_t Value);
  uint8_t rdSound(uint16_t Addr);
  void wrSound(uint16_t Addr, uint8_t Value);
};

#endif
