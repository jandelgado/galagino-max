#ifndef DORUNRUN_DIPSWITCHES_H
#define DORUNRUN_DIPSWITCHES_H

// MAME INPUT_PORTS_START(dorunrun), read through the TMS1025 input mux.
// DSW1 (SWA):
// bits 0-1 difficulty, 3 = 1 (beginner) .. 0 = 4 (advanced)
// bit 2 demo sounds, 1 = on
// bit 3 flip screen, 1 = off
// bit 4 difficulty of EXTRA, 1 = easy
// bit 5 cabinet, 0 = upright
// bit 6 special, 1 = given
// bit 7 lives, 1 = 3, 0 = 5
#define DORUNRUN_DSW1 0xdf

// DSW2 (SWB): bits 0-3 coin B, bits 4-7 coin A, 0xf = 1 coin 1 credit
#define DORUNRUN_DSW2 0xff

#endif
