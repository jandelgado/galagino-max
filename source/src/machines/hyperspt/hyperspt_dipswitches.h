#ifndef HYPERSPT_DIPSWITCHES_H
#define HYPERSPT_DIPSWITCHES_H

// MAME konami/hyperspt.cpp INPUT_PORTS_START( hyperspt ), active low

// DSW1 (0x1683): coinage, 0xff = 1 coin 1 credit on both slots
#define HYPERSPT_DSW1 0xff

// DSW2 (0x1600), MAME defaults
#define HYPERSPT_DSW2_GAME_OVER      0x01  // b0: after the last event 1 = game over, 0 = continues
#define HYPERSPT_DSW2_UPRIGHT        0x00  // b1: 0 upright, 1 cocktail
#define HYPERSPT_DSW2_DEMO_SOUND_OFF 0x04  // b2: 0 = demo sounds on
#define HYPERSPT_DSW2_KEEP_RECORDS   0x08  // b3: 1 = don't erase world records
#define HYPERSPT_DSW2_NORMAL_8       0x40  // b4-7: f0 easy 1 .. c0, b0 normal 1 .. 40, 30 difficult 1 .. 00
#define HYPERSPT_DSW2 (HYPERSPT_DSW2_GAME_OVER | HYPERSPT_DSW2_UPRIGHT | HYPERSPT_DSW2_KEEP_RECORDS | \
                       HYPERSPT_DSW2_NORMAL_8)

#endif
