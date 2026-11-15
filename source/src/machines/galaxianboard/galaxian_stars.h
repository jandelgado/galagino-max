#ifndef GALAXIAN_STARS_H
#define GALAXIAN_STARS_H

#include <stdint.h>

#include "../../emulation/blit.h"

// The star field of the Galaxian board (galaxian, mooncresta, scramble,
// supercobra): MAME's 17-bit LFSR, about 250 stars in fixed positions.
// The machine decides when and how they show.
class GalaxianStars {
public:
  void init(void);

  // Stars moved down by offset lines (0-287), only on black pixels: drawn
  // before the tiles, those cover them (galaxian, mooncresta)
  void drawScrolled(const blit::Strip &strip, uint16_t offset) const;

  // Every n-th star, unscrolled (scramble's blinking)
  void drawEvery(const blit::Strip &strip, uint8_t n) const;

private:
  struct Star {
    uint8_t x, y;    // panel position, y of lines 256-271 wrapped to 0-15
    uint16_t color;  // RGB565 byte-swapped
  };

  static const uint16_t MAX_STARS = 256;
  Star stars[MAX_STARS];
  uint16_t count = 0;
};

#endif
