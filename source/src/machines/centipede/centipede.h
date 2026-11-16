#ifndef CENTIPEDE_H
#define CENTIPEDE_H

#include "centipede_logo.h"
#include "centipede_dipswitches.h"
#include "centipede_board.h"
#include "../../emulation/pokey.h"

// Atari Centipede, MAME centiped3 (revision 3), atari/centiped.cpp.
// Centipede board (centipede_board.h) with one POKEY.
class centipede : public centipedeBoard {
protected:
  // ROM assets, unpacked into the Arena on first data()
  Asset<uint16_t[8], COMPRESSED> centipede_tiles;
  Asset<uint16_t[16], COMPRESSED> centipede_sprites;
  Asset<unsigned char, COMPRESSED> centipede_rom;
public:
  centipede();
  uint8_t machineType() override { return MCH_CENTIPEDE; }
  void renderAudio(int16_t *out, int n) override {
    Pokey::renderBank(pokey, soundregs, out, n);
    audioClampAll(out, n, AUDIO_MAX);
  }
  void reset() override;
  static const Logo &logo() { return centipede_logo; }
#ifdef LED_PIN
  static const CRGB MENU_LEDS[NUM_LEDS];
#endif

private:
  void mapMemory();
  static uint8_t main_read(m6502_t *, uint16_t);
  static void main_write(m6502_t *, uint16_t, uint8_t);
  bool pokey_running() const;
  uint8_t in1() const;
  uint8_t in3() const;

  static const Layout LAYOUT;
  uint32_t random_base = 0;  // cpu_clock() when SKCTL left reset
  uint8_t palette_ram[16] = {};
  Pokey pokey[1] = {Pokey(Pokey::CLOCKS_1512KHZ)};
};

#endif
