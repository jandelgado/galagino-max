// ============================================================================
// machines/jjack/jjack.cpp
//
// Jumping Jack (Universal 1984) on the docastle board class.
// ============================================================================
#include "../../catalog.h"
#ifdef GAME_JJACK

#include "jjack.h"
#include "jjack_dipswitches.h"
#include "jjack_main_rom.h"
#include "jjack_slave_rom.h"
#include "jjack_tiles.h"
#include "jjack_sprites.h"
#include "jjack_palette.h"

jjack::jjack()
  : docastle({jjack_main_rom_blob, jjack_slave_rom_blob, jjack_tiles_blob,
              jjack_sprites_blob, jjack_palette},
             Variant{DORUNRUN_MAP, ROT270, TILE_PENS_LOW_FRONT,
                     0, 0, 0, 0,  // main idle PC, no main poll loop
                     0, 0,        // slave idle PC, IRQ count
                     0,           // credits
                     JJACK_DSW1, JJACK_DSW2, false}) {}

#ifdef LED_PIN
// logo colors (quantized logos/jjack.png): yellow, olive, purple
static constexpr CRGB JJACK_LED_YELLOW(0xfaf636), JJACK_LED_OLIVE(0xaa9947);
static constexpr CRGB JJACK_LED_PURPLE(0x411332);

const CRGB jjack::MENU_LEDS[NUM_LEDS] = {
    JJACK_LED_PURPLE, JJACK_LED_OLIVE, JJACK_LED_YELLOW, JJACK_LED_YELLOW,
    JJACK_LED_YELLOW, JJACK_LED_OLIVE, JJACK_LED_PURPLE};

// blinks yellow while a credit waits for START
void jjack::gameLeds(CRGB *leds) {
  creditBlink(leds, MENU_LEDS, JJACK_LED_YELLOW);
}
#endif

#endif
