#ifndef ESB_DIPSWITCHES_H
#define ESB_DIPSWITCHES_H

// DSW0 (0x4340), MAME esb defaults
// bits 0-1 starting shields: 0 = 3, 1 = 2, 2 = 5, 3 = 4
// bits 2-3 difficulty: 0 = easy, 1 = moderate, 2 = hard, 3 = hardest
// bits 4-5 Jedi-letter mode: 0 = level only, 1 = level, 2 = increment only, 3 = increment
// bit  6   demo sounds: 0 = on, 1 = off
// bit  7   freeze: 0 = on, 1 = off
#define ESB_DSW0 0xb7

// DSW1 (0x4360), as Star Wars
// bits 0-1 coinage: 0 = free play, 1 = 1 coin 2 credits, 2 = 1 coin 1 credit, 3 = 2 coins 1 credit
// bits 2-3 right coin mech: 0 = x1, 1 = x4, 2 = x5, 3 = x6
// bit  4   left coin mech: 0 = x1, 1 = x2
// bits 5-7 bonus coin adder: 0 = none
#define ESB_DSW1 0x02

#endif
