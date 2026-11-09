#ifndef TNK3_DIPSWITCHES_H
#define TNK3_DIPSWITCHES_H

// Raw port values as read by the CPU (MAME snk/snk.cpp INPUT_PORTS tnk3).
// Bonus life "20k 60k 60k+" is DSW1 b7-6 plus DSW2 b0.

// DSW1
#define TNK3_DIP_BG_COLLISION    0b00000001 // "No BG Collision" cheat off
#define TNK3_DIP_UPRIGHT         0b00000000
#define TNK3_DIP_LIVES_3         0b00000100
#define TNK3_DIP_COIN_1C1C       0b00111000
#define TNK3_DIP_BONUS_A         0b11000000

#define TNK3_DIP_1 (TNK3_DIP_BG_COLLISION | TNK3_DIP_UPRIGHT | TNK3_DIP_LIVES_3 | \
                    TNK3_DIP_COIN_1C1C | TNK3_DIP_BONUS_A)

// DSW2
#define TNK3_DIP_BONUS_B         0b00000001
#define TNK3_DIP_NORMAL          0b00000100 // difficulty
#define TNK3_DIP_DEMO_SOUNDS_ON  0b00010000 // game mode
#define TNK3_DIP_DEMO_SOUNDS_OFF 0b00011000
#define TNK3_DIP_NO_FLIP         0b00100000
#define TNK3_DIP_UNUSED          0b01000000
#define TNK3_DIP_CONTINUE        0b00000000 // 5 times

#define TNK3_DIP_2 (TNK3_DIP_BONUS_B | TNK3_DIP_NORMAL | TNK3_DIP_NO_FLIP | TNK3_DIP_UNUSED | \
                    TNK3_DIP_CONTINUE)

#endif
