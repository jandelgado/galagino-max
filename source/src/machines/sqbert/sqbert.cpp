#include "../../catalog.h"
#ifdef GAME_SQBERT

#include "sqbert.h"
#include "sqbert_rom.h"
#include "sqbert_gfx.h"

// frame wait: "cmp ax,[0x60]; je $" at 0xbc1e until the NMI handler counts the
// frame (MAME trace of attract; no second copy in this ROM)
const sqbert::Board sqbert::BOARD = {QBERT_RAM_END, 0xa000, 0xa000, 0xbc1e, 0xbc1e, 0x0060, true, 0, 0};

sqbert::sqbert()
  : qbert(BOARD, {sqbert_main_rom_blob, sqbert_sound_rom_blob, sqbert_sc01_blob, sqbert_levels_blob,
                  sqbert_tiles_blob, sqbert_sprites_blob}) {}

#ifdef LED_PIN
// logo colors: title yellow, shadow red
static constexpr CRGB SQBERT_LED_YELLOW(0xdede00), SQBERT_LED_RED(0xef1021);

const CRGB sqbert::MENU_LEDS[NUM_LEDS] = {
    SQBERT_LED_RED, SQBERT_LED_YELLOW, SQBERT_LED_YELLOW, SQBERT_LED_YELLOW,
    SQBERT_LED_YELLOW, SQBERT_LED_YELLOW, SQBERT_LED_RED};

// red while the knocker (Q*bert falls off the pyramid) is driven
void sqbert::gameLeds(CRGB *leds) {
  ledSolidIf(leds, outputLatch & OUT_KNOCKER, SQBERT_LED_RED, MENU_LEDS);
}
#endif

#endif
