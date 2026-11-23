#ifndef SPRITEFLIP_H
#define SPRITEFLIP_H

#include <cstdint>

// Sprites are stored unflipped; blitters flip them at draw time instead of
// keeping pre-flipped copies in flash (and in the Arena once unpacked).
// "Rows" and "pixels" refer to the stored layout, which each machine maps to
// the screen its own way.

// Flip bits, same layout as the variant index of the former pre-flipped
// tables, so most machines pass `sprite.flags & 3` unchanged.
enum SpriteFlip : uint8_t {
  FLIP_NONE   = 0,
  FLIP_ROWS   = 1,  // reverse row order
  FLIP_PIXELS = 2,  // reverse pixel order within each row
};

// Reverses the order of the 16 2-bit pixels in a row word.
static inline uint32_t rev2bpp(uint32_t v) {
  v = (v >> 16) | (v << 16);
  v = ((v >> 8) & 0x00ff00ff) | ((v & 0x00ff00ff) << 8);
  v = ((v >> 4) & 0x0f0f0f0f) | ((v & 0x0f0f0f0f) << 4);
  v = ((v >> 2) & 0x33333333) | ((v & 0x33333333) << 2);
  return v;
}

// Reverses the order of the 8 4-bit pixels in a word.
static inline uint32_t rev4bpp(uint32_t v) {
  v = (v >> 16) | (v << 16);
  v = ((v >> 8) & 0x00ff00ff) | ((v & 0x00ff00ff) << 8);
  v = ((v >> 4) & 0x0f0f0f0f) | ((v & 0x0f0f0f0f) << 4);
  return v;
}

#endif
