#ifndef ASTDELUX_DIPSWITCHES_H
#define ASTDELUX_DIPSWITCHES_H

// MAME "astdelux" ports
// DSW1 (R5), read 2 bits at a time through a LS153:
//   bits 0-1 language: 0 English, 1 German, 2 French, 3 Spanish
//   bits 2-3 ships: 0x00 2, 0x04 3, 0x08 4, 0x0c 5 (one more without
//     bonus ship, one more at 2 coins per credit)
//   bit 4 minimum plays: 0 1, 1 2
//   bit 5 difficulty: 0 easy up to 30000 points, 1 hard
//   bits 6-7 bonus ship at: 0x00 10000, 0x40 12000, 0x80 15000, 0xc0 none
#define ASTDELUX_DSW1 0x04 // English, 3 ships, easy, bonus at 10000

// DSW2 (L8), on the POKEY's ALLPOT:
//   bits 0-1 coinage: 0 2C/1C, 1 1C/1C, 2 1C/2C, 3 free play
//   bits 2-3 right coin mech: 0x00 x6, 0x04 x5, 0x08 x4, 0x0c x1
//   bit 4 center coin mech: 0 x2, 1 x1
//   bits 5-7 bonus coins: 0x60 1 per 5, 0x80 2 per 4, 0xa0 1 per 4,
//     0xc0 1 per 2, 0xe0 none
#define ASTDELUX_DSW2 0xfd // 1 coin 1 credit, no bonus coins

#endif
