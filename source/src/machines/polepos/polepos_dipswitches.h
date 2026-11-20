#ifndef POLEPOS_DIPSWITCHES_H
#define POLEPOS_DIPSWITCHES_H

// MAME INPUT_PORTS( poleposa ) defaults (set polepos, World).
// DSWA (53xx):
//   b5-7 coin A (111 = 1 coin 1 credit, 110 = 3/1, 001 = 2/1, 010 = 3/2,
//        100 = 4/3, 011 = 1/2, 101 = 1/3, 000 = free play)
//   b3-4 coin B (11 = 1/1, 01 = 2/1, 10 = 3/2, 00 = 4/3)
//   b1-2 game time (11 = 90 s, 01 = 100 s, 10 = 110 s, 00 = 120 s)
//   b0   racing laps (1 = 3, upright; 0 = 4, sit-down)
#define POLEPOS_DSWA  0xFF

// DSWB (51xx):
//   b5-7 practice rank (011 = B; 111 = A, 101 = C, 001 = D, 110 = E,
//        010 = F, 100 = G, 000 = H)
//   b2-4 extended rank (101 = C; 111 = A, 011 = B, 001 = D, 110 = E,
//        010 = F, 100 = G, 000 = H)
//   b1   speed unit (0 = mph, 1 = km/h)
//   b0   demo sounds (0 = on), set at runtime from input->demoSoundsOff()
#define POLEPOS_DSWB  0x74
#define POLEPOS_DSWB_DEMO_OFF  0x01

#endif
