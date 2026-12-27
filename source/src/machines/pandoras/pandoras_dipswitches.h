#ifndef PANDORAS_DIPSWITCHES_H
#define PANDORAS_DIPSWITCHES_H

// MAME INPUT_PORTS_START( pandoras ) defaults, read by CPU B.
// DSW1 (0x1800): b0-3 coin A, b4-7 coin B (0xf = 1 coin 1 credit)
#define PANDORAS_DSW1  0xFF

// DSW2 (0x1c00):
//   b0-1 lives (11 = 3, 10 = 4, 01 = 5, 00 = 7)
//   b2   cabinet (0 = upright)
//   b3-4 bonus life (11 = 20k and every 60k, 10 = 30k and every 70k, 01 = 20k, 00 = 30k)
//   b5-6 difficulty (11 = easy, 10 = normal, 01 = difficult, 00 = very difficult)
//   b7   demo sounds (0 = on)
#define PANDORAS_DSW2  0x5B
#define PANDORAS_DSW2_DEMO_SOUND_OFF  0x80

// DSW3 (0x1a03): b0 freeze (1 = off), b1-7 unknown (off)
#define PANDORAS_DSW3  0xFF

#endif
