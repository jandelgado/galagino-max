#ifndef JJACK_DIPSWITCHES_H
#define JJACK_DIPSWITCHES_H

// MAME INPUT_PORTS_START(jjack), read through the TMS1025 input mux.
// DSW1 (SWA):
// bits 0-1 difficulty, 3 = easy .. 0 = hardest
// bit 2 rack test, 1 = off
// bit 3 flip screen, 1 = off
// bit 4 extra, 1 = easy
// bit 5 cabinet, 0 = upright
// bits 6-7 lives, 0 = 2, 3 = 3, 2 = 4, 1 = 5
#define JJACK_DSW1 0xdf

// DSW2 (SWB): bits 0-3 coin B, bits 4-7 coin A, 0xf = 1 coin 1 credit
#define JJACK_DSW2 0xff

#endif
