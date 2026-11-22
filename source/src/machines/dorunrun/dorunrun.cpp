// ============================================================================
// machines/dorunrun/dorunrun.cpp
//
// Do! Run Run (Universal 1984) on the docastle board class.
// ============================================================================
#include "../../catalog.h"
#ifdef GAME_DORUNRUN

#include "dorunrun.h"
#include "dorunrun_dipswitches.h"
#include "dorunrun_main_rom.h"
#include "dorunrun_slave_rom.h"
#include "dorunrun_tiles.h"
#include "dorunrun_sprites.h"
#include "dorunrun_palette.h"

dorunrun::dorunrun()
  : docastle({dorunrun_main_rom_blob, dorunrun_slave_rom_blob, dorunrun_tiles_blob,
              dorunrun_sprites_blob, dorunrun_palette},
             Variant{DORUNRUN_MAP, ROT0, TILE_PENS_LOW_FRONT,
                     0, 0, 0, 0,  // main idle loops: none yet
                     0, 0,        // slave idle loop: none yet
                     0,           // game state: not found yet
                     DORUNRUN_DSW1, DORUNRUN_DSW2}) {}

#ifdef LED_PIN
// logo colors (quantized logos/dorunrun.png): red, light blue, yellow
static constexpr CRGB DORUNRUN_LED_RED(0xd33d36), DORUNRUN_LED_BLUE(0x79b9f1);
static constexpr CRGB DORUNRUN_LED_YELLOW(0xf5db52);

const CRGB dorunrun::MENU_LEDS[NUM_LEDS] = {
    DORUNRUN_LED_RED, DORUNRUN_LED_BLUE, DORUNRUN_LED_YELLOW, DORUNRUN_LED_YELLOW,
    DORUNRUN_LED_YELLOW, DORUNRUN_LED_BLUE, DORUNRUN_LED_RED};

// blinks yellow while a credit waits for START
void dorunrun::gameLeds(CRGB *leds) {
  creditBlink(leds, MENU_LEDS, DORUNRUN_LED_YELLOW);
}
#endif

#endif
