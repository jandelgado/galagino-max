#ifndef ALPINE_DIPSWITCHES_H
#define ALPINE_DIPSWITCHES_H

// MAME alpine defaults.
// DSW1 (d40a):
//   b0-1 jump bonus (11 = 2000-4000, 10 = 1000-2500, 01 = 800-2000, 00 = 500-1500)
//   b2   unused (1)
//   b3-4 game time (11 = 2:30, 10 = 2:00, 01 = 1:30, 00 = 1:00)
//   b5   end of race time bonus (1 = 0:20, 0 = 0:10)
//   b6   flip screen (1 = off)
//   b7   cabinet (1 = upright)
#define ALPINE_DSW1  0xFF

// DSW2 (AY#0 port A): b0-3 coin A, b4-7 coin B (0 = 1 coin 1 credit)
#define ALPINE_DSW2  0x00

// DSW3 (AY#0 port B):
//   b0-1 1st extended time (11 = 25000, 10 = 20000, 01 = 15000, 00 = 10000)
//   b2-4 extended time every (111 = 12000 .. 000 = 5000)
//   b5   year display (1 = yes)
//   b6   hit detection (1 = normal game)
//   b7   coin slots (1 = A and B)
#define ALPINE_DSW3  0xFF

#endif
