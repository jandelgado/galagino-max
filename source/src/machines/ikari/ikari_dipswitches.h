#ifndef IKARI_DIPSWITCHES_H
#define IKARI_DIPSWITCHES_H

// Raw port values as read by the CPU (MAME snk/snk.cpp INPUT_PORTS ikari,
// ikarinc). Bonus life "50k 100k 100k+" is DSW1 b2 plus DSW2 b5-4.

// DSW1
#define IKARI_DIP_NO_KILLING      0b00000001 // players cannot kill each other
#define IKARI_DIP_SEPARATE_FIRE   0b00000010 // P1 & P2 fire buttons separate
#define IKARI_DIP_BONUS_A         0b00000100
#define IKARI_DIP_LIVES_5         0b00000000
#define IKARI_DIP_COIN_A_1C1C     0b00110000
#define IKARI_DIP_COIN_B_1C2C     0b00000000

#define IKARI_DIP_1 (IKARI_DIP_NO_KILLING | IKARI_DIP_SEPARATE_FIRE | IKARI_DIP_BONUS_A | \
                     IKARI_DIP_LIVES_5 | IKARI_DIP_COIN_A_1C1C | IKARI_DIP_COIN_B_1C2C)

// DSW2
#define IKARI_DIP_EASY            0b00000011 // difficulty
#define IKARI_DIP_DEMO_SOUNDS_ON  0b00001000 // game mode
#define IKARI_DIP_DEMO_SOUNDS_OFF 0b00001100
#define IKARI_DIP_BONUS_B         0b00110000
#define IKARI_DIP_UNUSED          0b11000000 // b7: no continue in ikarinc

#define IKARI_DIP_2 (IKARI_DIP_EASY | IKARI_DIP_BONUS_B | IKARI_DIP_UNUSED)

#endif
