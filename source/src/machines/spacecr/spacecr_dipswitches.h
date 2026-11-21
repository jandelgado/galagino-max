#ifndef SPACECR_DIPSWITCHES_H
#define SPACECR_DIPSWITCHES_H

// MAME spacecr defaults.
// DSW1 (d40a):
//   b0-2 unused (1 = off)
//   b3-4 lives (11 = 3, 10 = 4, 01 = 5, 00 = 6)
//   b5   unused (1 = off)
//   b6   flip screen (1 = off)
//   b7   cabinet (1 = upright)
#define SPACECR_DSW1  0xFF

// DSW2 (AY#0 port A): b0-3 coin A, b4-7 coin B (0 = 1 coin 1 credit)
#define SPACECR_DSW2  0x00

// DSW3 (AY#0 port B):
//   b0-4 unused (1 = off)
//   b5   year display (1 = yes)
//   b6   hit detection (1 = normal game, 0 = no hit)
//   b7   coin slots (1 = A and B)
#define SPACECR_DSW3  0xFF

#endif
