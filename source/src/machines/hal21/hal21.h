#ifndef HAL21_H
#define HAL21_H

#include "hal21_logo.h"
#include "hal21_arena_plan.h"
#include "../snk/snk_board.h"
#include "../../emulation/ay8910.h"
#include "../../emulation/seqlock.h"

// SNK HAL21 (MAME snk/snk.cpp, jcross board with hal21 maps). Board logic,
// text layer and sprite blit in snkBoard. Its own sound board: the sound
// Z80 takes an NMI per command and a 220 Hz IRQ, and drives two AY-3-8910.
class hal21 : public snkBoard {
protected:
  // ROM assets: flash or Arena block per layout in hal21_arena_plan.h
  // (romconv), unpacked in the ctor
  hal21_rom_a_asset hal21_rom_a;
  hal21_rom_b_asset hal21_rom_b;
  hal21_rom_snd_asset hal21_rom_snd;
  hal21_chars_asset hal21_chars;
  hal21_bg_asset hal21_bg;
  hal21_sp16_asset hal21_sp16;
  hal21_palette_asset hal21_palette;
  hal21_sprite_shadow_asset hal21_sprite_shadow;
  hal21_bg_shadow_asset hal21_bg_shadow;
  // CPU A and B run most instructions; the bg tiles are read for every
  // pixel row: in flash goes the sound ROM (its CPU idles most of the time)
  static constexpr const char *ARENA_RAM[] = { "hal21_rom_a", "hal21_rom_b", "hal21_bg" };
  static constexpr const char *ARENA_FLASH[] = { "hal21_rom_snd" };

public:
  hal21();
  uint8_t machineType() override { return MCH_HAL21; }
  void reset() override;
  unsigned char opZ80(unsigned short Addr) override;
  unsigned char rdZ80(unsigned short Addr) override;
  void wrZ80(unsigned short Addr, unsigned char Value) override;
  void run_frame() override;
  void prepare_frame() override;
  void render_row(short row) override;
  void renderAudio(int16_t *out, int n) override;
  static const Logo &logo() { return hal21_logo; }
#ifdef LED_PIN
  static void menuLeds(CRGB *leds);
  void gameLeds(CRGB *leds) override;
#endif

private:
  // memory[] layout
  static const uint16_t SPR_RAM = 0x0000;   // A $E000-$E7FF, B $C000: sprites + work
  static const uint16_t BG_RAM = 0x0800;    // A $E800-$F7FF, B $D000-$DFFF
  static const uint16_t TX_RAM = 0x1800;    // A $F800-$FFFF, B $E800-$EFFF: text + work
  static const uint16_t SOUND_RAM = 0x2000; // sound $8000-$87FF
  static const uint16_t RAM_END = 0x2800;
  static_assert(RAM_END <= RAMSIZE, "hal21 RAM does not fit memory[]");

  static const uint8_t SPRITES = 50;
  static_assert(SPRITES <= MAX_SPRITES, "hal21 sprites do not fit spr_list");

  // bg: 64 x 64 tiles of 8 x 8, 1 byte each; the render reads a window of
  // 37 tile columns (288 + 7 px) by 28 tile rows (216 + 7 px)
  static const uint8_t BG_TILES = 64;
  static const uint8_t BG_WIN_COLS = 37;
  static const uint8_t BG_WIN_ROWS = 28;

  static const uint8_t AY_CHIPS = 2;
  static const uint8_t AY_INC = 10;  // 2 MHz / 8 / 24 kHz
  static const uint8_t AY_GAIN = 5;  // 2 chips x 3 voices x 15 x 5 < AUDIO_MAX
  static_assert(AY_CHIPS * Ay8910::REG_COUNT <= sizeof(soundregs), "AY registers do not fit soundregs");

  static uint8_t readIn1(unsigned keys);

  // cached Asset::data()
  const uint32_t (*bg_tiles)[8] = nullptr;
  const uint32_t (*sp16_gfx)[32] = nullptr;

  // latches written by CPU A
  uint16_t bg_x = 0, bg_y = 0;
  uint16_t sp_x = 0, sp_y = 0;
  uint16_t bg_bank = 0;  // tile code offset, 0 or 0x100
  uint8_t bg_color = 0;  // palette set of the whole bg layer
#ifdef LED_PIN
  volatile uint8_t led_bomb = 0; // frames left, set by the emulation core
#endif

  // sound board (emulation core): AY registers in machineBase::soundregs,
  // the address latch of each chip, the NMI line as last seen, IRQ0 held until taken, cycles towards
  // the next 220 Hz tick (in units of 1 / 220 cycle)
  uint8_t ay_addr[AY_CHIPS] = {};
  bool snd_nmi_line = false;
  bool snd_irq = false;
  bool snd_ei = false; // last opcode was EI
  uint32_t snd_tick = 0;
  int32_t snd_budget = 0;
  Ay8910 ay[AY_CHIPS] = {Ay8910(AY_INC, AY_GAIN), Ay8910(AY_INC, AY_GAIN)};

  // render input as of the vblank IRQ (see seqlock.h): sprites, the bg
  // window from tile column bg_col0 / row bg_row0, text RAM, scroll
  struct VideoState {
    uint8_t spr[SPRITES][4];
    uint8_t bg[BG_WIN_COLS][BG_WIN_ROWS];
    uint8_t tx[TX_PAGE];
    uint8_t tx_edge[TX_EDGE_COLS][TX_ROWS];
    uint16_t bg_x, bg_y, sp_x, sp_y;
    uint16_t bg_bank;
    uint8_t bg_color;
    uint8_t bg_col0, bg_row0;
  };
  Seqlock<VideoState> vblank;
  VideoState video = {};

  void latchVideo() override;
  void runSound(int32_t cycles) override;
  int32_t soundSchedule(Z80 &z);
  uint16_t soundRd16(uint16_t addr);
  void soundWr16(uint16_t addr, uint16_t value);
  uint16_t soundPop(Z80 &z);
  void soundPush(Z80 &z, uint16_t value);
  void soundAdvance(uint16_t task);
  uint8_t bgIndex(int x, int u) const override;
  const uint8_t *bgCell(int x, int ty) const;
  void blitBgLine(uint16_t *dst, int x);
  uint8_t rdA(uint16_t Addr);
  void wrA(uint16_t Addr, uint8_t Value);
  uint8_t rdSound(uint16_t Addr);
  void wrSound(uint16_t Addr, uint8_t Value);
};

#endif
