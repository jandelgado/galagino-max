#include "../../catalog.h"
#ifdef GAME_MAPPY

#include "mappy.h"

static const FlashAsset<unsigned short[16], PLAIN> MAPPY_CMAP_SPRITES = {
    mappy_colormap_sprites, sizeof(mappy_colormap_sprites) / sizeof(mappy_colormap_sprites[0]), 0};

static const uint8_t MAPPY_DEMO_SOUNDS = 0x20;   // DSW1

// wait loops (MAME dasm):
//   main a021 LDA $1382 / BEQ $a021
//   sub  e052 LDA $010a / BEQ $e052   (shared RAM, written by the main CPU)
mappy::mappy()
    : namcoSuperPacBoard(Board{mappy_rom_main_blob, mappy_rom_sub_blob, mappy_tilemap_blob,
                               mappy_sprites_blob, MAPPY_CMAP_SPRITES, mappy_colormap_tiles,
                               mappy_colormap_tiles_prio, mappy_wavetable, 0xA000, 0x0F, 0x7F,
                               IO_58XX, IO_58XX, STICK_2WAY, MAPPY_DSW0, MAPPY_DSW1, MAPPY_DSW2,
                               MAPPY_DEMO_SOUNDS, {0xA021, 0x1382, EXTENDED},
                               {0xE052, 0x010A, EXTENDED}}) {}

#endif // GAME_MAPPY
