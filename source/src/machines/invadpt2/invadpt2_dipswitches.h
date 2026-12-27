#ifndef INVADPT2_DIPSWITCHES_H
#define INVADPT2_DIPSWITCHES_H

// SW1, read on port 2
// Bit 0: lives
#define INVADPT2_DIP_LIVES_3        0x00
#define INVADPT2_DIP_LIVES_4        0x01

// Bit 3: name entry lets the owner preset high score and name
#define INVADPT2_DIP_GAME_MODE      0x00
#define INVADPT2_DIP_NAME_ENTRY     0x08

// Bit 7: coin info in attract mode
#define INVADPT2_DIP_COININFO_ON    0x00
#define INVADPT2_DIP_COININFO_OFF   0x80

#define INVADPT2_DIP (INVADPT2_DIP_LIVES_3 | INVADPT2_DIP_GAME_MODE | INVADPT2_DIP_COININFO_ON)

#endif
