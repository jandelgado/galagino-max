#ifndef ASTEROIDS_H
#define ASTEROIDS_H

#include "asteroids_logo.h"
#include "asteroids_dipswitches.h"
#include "asteroids_board.h"

// Atari Asteroids, MAME asteroid (rev 4), atari/asteroid.cpp: the board
// (asteroids_board.h) with fully discrete sound.
class asteroids : public asteroidsBoard {
protected:
  // ROM assets, unpacked into the Arena on first data()
  Asset<unsigned char, COMPRESSED> asteroids_rom;
  Asset<unsigned char, COMPRESSED> asteroids_vrom;
public:
  asteroids();
  uint8_t machineType() override { return MCH_ASTEROIDS; }
  void renderAudio(int16_t *out, int n) override { sound.render(soundregs, out, n); }
  void reset() override;
  static const Logo &logo() { return asteroids_logo; }
#ifdef LED_PIN
  static const CRGB MENU_LEDS[NUM_LEDS];
  void gameLeds(CRGB *leds) override;
#endif

private:
  void gameWrite(uint16_t a, uint8_t v) override;

  uint8_t lamps = 0;     // outlatch bits 0-1: START lamps, active high here
  AsteroidsSound sound;
};

#endif
