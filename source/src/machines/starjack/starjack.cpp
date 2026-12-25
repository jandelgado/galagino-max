#include "../../catalog.h"
#ifdef GAME_STARJACK

#include "starjack.h"
#include "starjack_logo.h"
#include "starjack_main_rom.h"
#include "starjack_sound_rom.h"
#include "starjack_tiles.h"
#include "starjack_tile_map.h"
#include "starjack_sprites.h"
#include "starjack_lookup_prom.h"

starjack::starjack() : system1(Roms{
    starjack_main_rom_blob, starjack_sound_rom_blob, starjack_tiles_blob, starjack_tile_map_blob,
    starjack_sprites_blob, starjack_lookup_prom_blob,
}, Config{system1_video::VISAREA_SCROLL, false}) {
  // MAME 0.289: slower sound clock than the other System 1 games
  sn[0] = Sn76489(Sn76489::INC_2500KHZ);
  sn[1] = Sn76489(Sn76489::INC_1250KHZ);
}

const Logo &starjack::logo(void) {
  return starjack_logo;
}

#ifdef LED_PIN
// logo colors: cyan "JACKER", white "STAR", dark cyan
static constexpr CRGB STARJACK_LED_CYAN = CRGB(0x00c8dc);
static constexpr CRGB STARJACK_LED_WHITE = CRGB(0xffffff);
static constexpr CRGB STARJACK_LED_DARK = CRGB(0x0098a8);

const CRGB starjack::MENU_LEDS[NUM_LEDS] = {
    STARJACK_LED_DARK, STARJACK_LED_CYAN, STARJACK_LED_CYAN, STARJACK_LED_WHITE,
    STARJACK_LED_CYAN, STARJACK_LED_CYAN, STARJACK_LED_DARK};

// white while the collision hardware reports a hit, else the menu colors
void starjack::gameLeds(CRGB *leds) {
  ledSolidIf(leds, collided(), STARJACK_LED_WHITE, MENU_LEDS);
}
#endif

#endif // GAME_STARJACK
