#ifndef INVADPT2_H
#define INVADPT2_H

#include "../spaceinvaders/spaceinvaders.h"
#include "invadpt2_logo.h"

// Space Invaders Part II (Taito 1979), MAME midw8080/8080bw.cpp, set
// invadpt2: the Space Invaders board with 2 KB more ROM at 4000 and a color
// board. A PROM per player gives each 8x8 cell its color; while a base
// explodes the whole screen is red.
class invadpt2 : public spaceinvaders {
public:
  invadpt2();

  uint8_t machineType() override { return MCH_INVADPT2; }
  static const Logo &logo(void) { return invadpt2_logo; }

  void reset() override;
  void start(void) override;
  unsigned char inZ80(unsigned short Port) override;
  void outZ80(unsigned short Port, unsigned char Value) override;
  void render_row(short row) override;

#ifdef LED_PIN
  static const CRGB MENU_LEDS[NUM_LEDS];
  void gameLeds(CRGB *leds) override;
#endif

private:
  Asset<unsigned char, COMPRESSED> invadpt2_colors;
  const uint8_t *colors;   // two maps of 32x32 cells, player 1 and 2

  // output latches
  bool screen_red;   // port 3 bit 2
  bool sound_on;     // port 3 bit 5: amplifier
  uint8_t port5;     // fleet and saucer hit sounds, bit 5: color map
};

#endif
