#ifndef POLEPOS2_DIPSWITCHES_H
#define POLEPOS2_DIPSWITCHES_H

// MAME INPUT_PORTS( polepos2j ) defaults (set polepos2, Japan).
// DSWA (53xx):
//   b5-7 coin A (111 = 1 coin 1 credit, 110 = 3/1, 001 = 2/1, 010 = 3/2,
//        100 = 4/3, 011 = 1/2, 101 = 1/3, 000 = free play)
//   b3-4 coin B (11 = 1/1, 01 = 2/1, 10 = 3/2, 00 = 4/3)
//   b2   speed unit (0 = mph, 1 = km/h)
//   b1   demo sounds (0 = off), cleared at runtime by input->demoSoundsOff()
//   b0   freeze (0 = on)
#define POLEPOS2_DSWA  0xFF
#define POLEPOS2_DSWA_DEMO_OFF  0x02

// DSWB (51xx):
//   b7   game time (1 = 90 s, 0 = 120 s)
//   b5-6 practice rank (11 = B; 01 = A, 10 = C, 00 = D)
//   b3-4 extended rank (11 = B; 01 = A, 10 = C, 00 = D)
//   b1-2 goal (11 = 4; 01 = 3, 10 = 5, 00 = 6)
//   b0   speed (1 = average, 0 = high)
#define POLEPOS2_DSWB  0xFF

#endif
