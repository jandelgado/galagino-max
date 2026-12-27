#ifndef ASTDELUX_H
#define ASTDELUX_H

#include "astdelux_logo.h"
#include "astdelux_dipswitches.h"
#include "../asteroids/asteroids_board.h"
#include "../../emulation/er2055.h"
#include "../../emulation/pokey.h"

// Atari Asteroids Deluxe, MAME astdelux (rev 3), atari/asteroid.cpp: the
// Asteroids board (asteroids_board.h) with a POKEY for all tones, only
// thrust and explosions discrete, an ER2055 high score EAROM and a cyan
// overlay on the monitor.
//
// Controls: stick left/right rotates, up thrusts, down (or B) shields,
// FIRE fires. Shields are held, and START held resets the machine, so they
// are not on START as Asteroids' hyperspace.
class astdelux : public asteroidsBoard {
protected:
  // ROM assets, unpacked into the Arena on first data()
  Asset<unsigned char, COMPRESSED> astdelux_rom;
  Asset<unsigned char, COMPRESSED> astdelux_vrom;
public:
  astdelux();
  uint8_t machineType() override { return MCH_ASTDELUX; }
  void renderAudio(int16_t *out, int n) override;
  void reset() override;
  static const Logo &logo() { return astdelux_logo; }
#ifdef LED_PIN
  static const CRGB MENU_LEDS[NUM_LEDS];
  void gameLeds(CRGB *leds) override;
#endif

private:
  uint8_t gameRead(uint16_t a) override;
  void gameWrite(uint16_t a, uint8_t v) override;
  void latchWritten(uint8_t latch) override;
  uint8_t pokey_read(uint8_t reg) const;
  void pokey_write(uint8_t reg, uint8_t v);

  Er2055 earom;
  bool pokey_running = false;
  uint32_t random_base = 0; // CPU cycle of the last SKCTL reset release
  Pokey pokey;
  AsteroidsNoise noise;
};

#endif
