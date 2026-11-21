#ifndef BIOATACK_DIPSWITCHES_H
#define BIOATACK_DIPSWITCHES_H

// MAME bioatack defaults.
// DSW1 (d40a):
//   b0-1 bonus life (11 = 5000, 10 = 10000, 01 = 15000, 00 = 20000)
//   b2   unknown (1 = off)
//   b3-4 lives (11 = 3, 10 = 4, 01 = 5, 00 = 6)
//   b5   unknown (1 = off)
//   b6   flip screen (0 = off)
//   b7   cabinet (0 = upright)
#define BIOATACK_DSW1  0x3F

// DSW2 (AY#0 port A): b0-3 coin A, b4-7 coin B (0 = 1 coin 1 credit)
#define BIOATACK_DSW2  0x00

// DSW3 (AY#0 port B):
//   b0-4 unknown (1 = off)
//   b5   year display (1 = yes)
//   b6   hit detection (1 = normal game, 0 = no hit)
//   b7   coin slots (1 = A and B)
#define BIOATACK_DSW3  0xFF

#endif
