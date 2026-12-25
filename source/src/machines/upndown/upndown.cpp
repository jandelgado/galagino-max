#include "../../catalog.h"
#ifdef GAME_UPNDOWN

#include "upndown.h"
#include "upndown_logo.h"
#include "upndown_main_rom.h"
#include "upndown_sound_rom.h"
#include "upndown_tiles.h"
#include "upndown_tile_map.h"
#include "upndown_sprites.h"
#include "upndown_lookup_prom.h"

// full 256 px visarea (sys1ppi); one button: FIRE jumps
upndown::upndown() : system1(Roms{
    upndown_main_rom_blob, upndown_sound_rom_blob, upndown_tiles_blob, upndown_tile_map_blob,
    upndown_sprites_blob, upndown_lookup_prom_blob,
}, Config{system1_video::VISAREA_FULL, false}) {
  // MAME 0.289: slower sound clock than the other System 1 games
  sn[0] = Sn76489(Sn76489::INC_2500KHZ);
  sn[1] = Sn76489(Sn76489::INC_2500KHZ);
}

const Logo &upndown::logo(void) {
  return upndown_logo;
}

#ifdef LED_PIN
// from logos/upndown.png: yellow letters, green outline, navy shadow
static constexpr CRGB UPNDOWN_LED_A = CRGB(0xedcb0b);
static constexpr CRGB UPNDOWN_LED_B = CRGB(0x157360);
static constexpr CRGB UPNDOWN_LED_C = CRGB(0x192049);
static constexpr CRGB UPNDOWN_LED_HIT = CRGB(0xffffff);

const CRGB upndown::MENU_LEDS[NUM_LEDS] = {
    UPNDOWN_LED_C, UPNDOWN_LED_B, UPNDOWN_LED_A, UPNDOWN_LED_A,
    UPNDOWN_LED_A, UPNDOWN_LED_B, UPNDOWN_LED_C};

// white while the collision hardware reports a hit, else the menu colors
void upndown::gameLeds(CRGB *leds) {
  ledSolidIf(leds, collided(), UPNDOWN_LED_HIT, MENU_LEDS);
}
#endif

#endif // GAME_UPNDOWN
