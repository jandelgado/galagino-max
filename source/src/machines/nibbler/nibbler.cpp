#include "../../catalog.h"
#ifdef GAME_NIBBLER

#include "nibbler.h"
#include "nibbler_rom.h"
#include "nibbler_gfx.h"
#include "nibbler_proms.h"
#include "nibbler_sound_rom.h"

nibbler::nibbler()
  : fantasyBoard(NIBBLER_DSW, nibbler_proms),
    nibbler_tiles(nibbler_tiles_blob),
    nibbler_rom(nibbler_rom_blob),
    nibbler_sound_rom(nibbler_sound_rom_blob) {
  rom_ptr = nibbler_rom.data();
  sound_rom_ptr = nibbler_sound_rom.data();
  sound_rom_size = nibbler_sound_rom.size();
  bg_tiles = nibbler_tiles.data();
}

#endif // GAME_NIBBLER
