#ifndef ASO_DIPSWITCHES_H
#define ASO_DIPSWITCHES_H

// Raw port values as read by the CPU (MAME snk/snk.cpp INPUT_PORTS aso).
// Bonus life "50k 100k 100k+" is DSW1 b7-6 plus DSW2 b0.

// DSW1
#define ASO_DIP_CONTINUE         0b00000000 // 3 times
#define ASO_DIP_UPRIGHT          0b00000000
#define ASO_DIP_LIVES_3          0b00000100
#define ASO_DIP_COIN_1C1C        0b00111000
#define ASO_DIP_BONUS_A          0b11000000

#define ASO_DIP_1 (ASO_DIP_CONTINUE | ASO_DIP_UPRIGHT | ASO_DIP_LIVES_3 | ASO_DIP_COIN_1C1C | \
                   ASO_DIP_BONUS_A)

// DSW2
#define ASO_DIP_BONUS_B          0b00000001
#define ASO_DIP_NORMAL           0b00000100 // difficulty
#define ASO_DIP_DEMO_SOUNDS_ON   0b00000000
#define ASO_DIP_DEMO_SOUNDS_OFF  0b00001000
#define ASO_DIP_NO_CHEAT         0b00010000 // "All Ships at Start" off
#define ASO_DIP_NO_FLIP          0b00100000
#define ASO_DIP_START_AREA_1     0b11000000

#define ASO_DIP_2 (ASO_DIP_BONUS_B | ASO_DIP_NORMAL | ASO_DIP_NO_CHEAT | ASO_DIP_NO_FLIP | \
                   ASO_DIP_START_AREA_1)

#endif
