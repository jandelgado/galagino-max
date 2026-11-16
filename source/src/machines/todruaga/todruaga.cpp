#include "../../catalog.h"
#ifdef GAME_TODRUAGA

#include "todruaga.h"

// wait loops (MAME dasm):
//   main dd14 LDA $1000 / BEQ $dd14
//   sub  e431 LDA <$a1  / BEQ $e431   (shared RAM, written by the main CPU)
todruaga::todruaga()
    : namcoSuperPacBoard(Board{todruaga_rom_main_blob, todruaga_rom_sub_blob,
                               todruaga_tilemap_blob, todruaga_sprites_blob,
                               todruaga_colormap_sprites_blob, todruaga_colormap_tiles,
                               todruaga_colormap_tiles_prio, todruaga_wavetable, 0x8000, 0x3F,
                               0xFF, IO_58XX, IO_56XX, STICK_4WAY, TODRUAGA_DSW0, TODRUAGA_DSW1,
                               TODRUAGA_DSW2, 0, {0xDD14, 0x1000, EXTENDED},
                               {0xE431, 0xA1, DIRECT}}) {}

#endif // GAME_TODRUAGA
