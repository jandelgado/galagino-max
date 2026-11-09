#ifndef IKARI_H
#define IKARI_H

#include "ikari_logo.h"
#include "ikari_arena_plan.h"
#include "../snk/snk_board.h"
#include "../../emulation/seqlock.h"

// SNK Ikari Warriors, MAME set ikarijpb (Korean joystick bootleg: the
// stick also sets the rotary nibble, the player fires where he faces).
// CPU A and B: Z80 3.35 MHz sharing bg, sprite and text RAM, each starts
// the other's NMI by a read. Sound: Z80 4 MHz with two YM3526. Board
// logic, text layer and sprite blit in snkBoard.
class ikari : public snkBoard {
protected:
  // ROM assets: flash or Arena block per layout in ikari_arena_plan.h
  // (romconv), unpacked in the ctor
  ikari_rom_a_asset ikari_rom_a;
  ikari_rom_b_asset ikari_rom_b;
  ikari_rom_snd_asset ikari_rom_snd;
  ikari_chars_asset ikari_chars;
  ikari_palette_asset ikari_palette;
  ikari_bg_shadow_asset ikari_bg_shadow;
  // larger than any Arena block: flash, read per visible line
  Asset<uint32_t[32], PLAIN> ikari_bg;
  Asset<uint32_t[32], PLAIN> ikari_sp16;
  Asset<uint32_t[128], PLAIN> ikari_sp32;
  // CPU A and B step up to 9300 instructions a frame each, the sound CPU
  // a few hundred: where one ROM must stay in flash, it is the sound ROM
  static constexpr const char *ARENA_RAM[] = { "ikari_rom_a", "ikari_rom_b" };

public:
  ikari();
  uint8_t machineType() override { return MCH_IKARI; }
  void reset() override;
  unsigned char opZ80(unsigned short Addr) override;
  unsigned char rdZ80(unsigned short Addr) override;
  void wrZ80(unsigned short Addr, unsigned char Value) override;
  void run_frame() override;
  void prepare_frame() override;
  void render_row(short row) override;
  static const Logo &logo() { return ikari_logo; }
#ifdef LED_PIN
  static void menuLeds(CRGB *leds);
  void gameLeds(CRGB *leds) override;
#endif

private:
  static const uint8_t SP16_COUNT = 50;
  static const uint8_t SP32_COUNT = 25;
  static const uint16_t BG_BYTES = 0x800;

  // memory[] layout; CPU A and B see the same RAM
  static const uint16_t BG_RAM = 0x0000;   // $D000-$D7FF, mirror $D800
  static const uint16_t RAM_E000 = 0x0800; // $E000-$F7FF sprites + work, $F800 text + work
  static const uint16_t SOUND_RAM = 0x2800; // sound CPU $C000-$CFFF
  static const uint16_t RAM_END = 0x3800;
  static_assert(RAM_END <= RAMSIZE, "ikari RAM does not fit memory[]");

  static const uint8_t CHIPS = 2;
  static_assert(SP16_COUNT + SP32_COUNT <= MAX_SPRITES, "ikari sprites do not fit spr_list");

  // cached Asset::data()
  const uint32_t (*bg_tiles)[32] = nullptr;
  const uint32_t (*sp16_gfx)[32] = nullptr;
  const uint32_t (*sp32_gfx)[128] = nullptr;

  // latches written by CPU A (scroll) and both CPUs (hardflags)
  uint16_t bg_x = 0, bg_y = 0;
  uint16_t sp16_x = 0, sp16_y = 0;
  uint16_t sp32_x = 0, sp32_y = 0;
  uint16_t hf_x = 0, hf_y = 0;
  uint8_t tx_bank = 0; // $C980: b4 char bank, b0 palette offset (test mode)
#ifdef LED_PIN
  uint8_t led_frame = 0;          // gameLeds() animation counter
  volatile uint8_t led_blast = 0; // frames left, set by the emulation core
  volatile uint8_t led_boom = 0;  // frames left, set by the emulation core
  uint8_t led_death = 0;          // frames left
  bool led_dying = false;         // player 1 dying flag, last gameLeds()
#endif

  Ym3526Fm fm[CHIPS];
  Ym3526 ym[CHIPS] = {Ym3526(&fm[0]), Ym3526(&fm[1])}; // after fm[], which it points into

  // render input as of the vblank IRQ (see seqlock.h): sprite blocks,
  // bg RAM (scrolled), the text RAM the 36 x 28 map reads, scroll
  struct VideoState {
    uint8_t sp32[SP32_COUNT][4];
    uint8_t sp16[SP16_COUNT][4];
    uint8_t bg[BG_BYTES];
    uint8_t tx[TX_PAGE];
    uint8_t tx_edge[TX_EDGE_COLS][TX_ROWS];
    uint16_t bg_x, bg_y, sp16_x, sp16_y, sp32_x, sp32_y;
    uint8_t tx_bank;
  };
  Seqlock<VideoState> vblank;
  VideoState video = {};

  void latchVideo() override;
  void addSprites(const uint8_t (*e)[4], uint8_t first, uint8_t last, uint16_t x0, uint16_t y0,
                  uint8_t size);
  const uint32_t *bgTile(int x, int ty, uint8_t *color) const;
  uint8_t bgIndex(int x, int u) const override;
  void blitBgLine(uint16_t *dst, int x);
  static uint8_t hardflagsCheck(const uint8_t *sr, uint16_t x0, uint16_t y0, uint8_t n);
  uint8_t hardflags8(uint8_t first) const;
  uint8_t hardflags7() const;
  uint8_t rdCommon(uint16_t Addr);
  uint8_t rdA(uint16_t Addr);
  uint8_t rdB(uint16_t Addr);
  void wrCommon(uint16_t Addr, uint8_t Value);
  void wrA(uint16_t Addr, uint8_t Value);
  void wrB(uint16_t Addr, uint8_t Value);
  uint8_t rdSound(uint16_t Addr);
  void wrSound(uint16_t Addr, uint8_t Value);
};

#endif
