#ifndef MILLIPEDE_H
#define MILLIPEDE_H

#include "millipede_logo.h"
#include "millipede_dipswitches.h"
#include "../centipede/centipede_board.h"
#include "../../emulation/pokey.h"

// Atari Millipede, MAME milliped, atari/centiped.cpp. Centipede board
// (centipede_board.h) with a new memory map, two tile banks, color banks
// and two POKEYs.
class millipede : public centipedeBoard {
protected:
  // ROM assets, unpacked into the Arena on first data()
  Asset<uint16_t[8], COMPRESSED> millipede_tiles;
  Asset<uint16_t[16], COMPRESSED> millipede_sprites;
  Asset<unsigned char, COMPRESSED> millipede_rom;
public:
  millipede();
  uint8_t machineType() override { return MCH_MILLIPEDE; }
  void renderAudio(int16_t *out, int n) override {
    Pokey::renderBank(pokey, soundregs, out, n);
    audioClampAll(out, n, AUDIO_MAX);
  }
  void reset() override;
  static const Logo &logo() { return millipede_logo; }
#ifdef LED_PIN
  static const CRGB MENU_LEDS[NUM_LEDS];
#endif

private:
  void mapMemory();
  static uint8_t main_read(m6502_t *, uint16_t);
  static void main_write(m6502_t *, uint16_t, uint8_t);
  bool pokey_running(int n) const;
  uint8_t pokey_read(int n, uint8_t reg);
  void pokey_write(int n, uint8_t reg, uint8_t v);
  uint8_t in0() const;
  uint8_t in1() const;
  uint8_t in2() const;

  static const Layout LAYOUT;
  uint32_t random_base[2] = {};  // cpu_clock() when SKCTL left reset, per POKEY
  uint8_t allpot[2] = {};        // ALLPOT latch, read back while in reset
  bool tben = false;             // outlatch 5, low: P8 DIPs on IN0/IN1
  uint8_t palette_ram[32] = {};

  // memory[]: work RAM 0x0000-0x03ff, then video RAM 0x1000-0x13ff
  // (playfield 0x3c0 + sprites 0x40). soundregs: POKEY n registers at
  // n * Pokey::REG_COUNT, layout in pokey.h (20 of 80 bytes).
  static const uint16_t VIDEO_RAM = 0x0400;
  static_assert(VIDEO_RAM + 0x400 <= RAMSIZE, "video RAM exceeds memory");
  Pokey pokey[2] = {Pokey(Pokey::CLOCKS_1512KHZ), Pokey(Pokey::CLOCKS_1512KHZ)};
};

#endif
