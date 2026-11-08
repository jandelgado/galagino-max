#ifndef IKARI_H
#define IKARI_H

#include "ikari_logo.h"
#include "ikari_arena_plan.h"
#include "../machineBase.h"

// SNK Ikari Warriors, MAME set ikarijpb (Korean joystick bootleg: the
// stick also sets the rotary nibble, the player fires where he faces).
// CPU A and B: Z80 3.35 MHz sharing bg, sprite and text RAM, each starts
// the other's NMI by a read. Sound: Z80 4 MHz with two YM3526.
//
// ROT270 onto the panel, 216 columns:
//   native x' (0..287) -> panel row 287 - x'
//   native y' (0..215) -> panel column y'
class ikari : public machineBase {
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

public:
  ikari();
  uint8_t machineType() override { return MCH_IKARI; }
  const int renderWidth() override { return WIDTH; }
  const int renderBuffer() override { return WIDTH * 2 * 8; }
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
  static const int WIDTH = 216;

  // memory[] layout; CPU A and B see the same RAM
  static const uint16_t BG_RAM = 0x0000;   // $D000-$D7FF, mirror $D800
  static const uint16_t RAM_E000 = 0x0800; // $E000-$F7FF sprites + work, $F800 text + work
  static const uint16_t RAM_END = 0x2800;
  static_assert(RAM_END <= RAMSIZE, "ikari RAM does not fit memory[]");

  static const uint8_t CPU_A = 0;
  static const uint8_t CPU_B = 1;
  static const uint8_t MAIN_CPUS = 2;

  // cached Asset::data()
  const uint8_t *rom_a = nullptr;
  const uint8_t *rom_b = nullptr;

  // latches written by CPU A (scroll) and both CPUs (hardflags)
  uint16_t bg_x = 0, bg_y = 0;
  uint16_t sp16_x = 0, sp16_y = 0;
  uint16_t sp32_x = 0, sp32_y = 0;
  uint16_t hf_x = 0, hf_y = 0;

  // NMI lines: a read by the other CPU asserts, a write by the owner acks;
  // the Z80 takes NMI on the rising edge
  bool nmi_line[MAIN_CPUS] = {};
  bool nmi_pending[MAIN_CPUS] = {};
  bool irq_pending[MAIN_CPUS] = {}; // irq0_line_hold at vblank

  // sound board (emulation core): latch and status bits (MAME sound_status)
  uint8_t sound_latch = 0;
  uint8_t sound_status = 0;

  static uint8_t hardflagsCheck(const uint8_t *sr, uint16_t x0, uint16_t y0, uint8_t n);
  static uint8_t readIn1(unsigned keys);
  uint8_t hardflags8(uint8_t first) const;
  uint8_t hardflags7() const;
  uint8_t rdCommon(uint16_t Addr);
  uint8_t rdA(uint16_t Addr);
  uint8_t rdB(uint16_t Addr);
  void wrCommon(uint16_t Addr, uint8_t Value);
  void wrA(uint16_t Addr, uint8_t Value);
  void wrB(uint16_t Addr, uint8_t Value);
  void assertNmi(uint8_t c);
  void runCpu(uint8_t c, int32_t cycles);
};

#endif
