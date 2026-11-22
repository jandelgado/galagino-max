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

// idle loops (ROM disassembly), left only by an IRQ:
// main 0x082d ei / jr $082d
// slave 0x0224 ei / ld hl,$8050 / ld a,(hl) / cp $08 / jr c,$0224 (IRQ count, 8 a
// frame), the docastle slave loop
// main 0x0050 ldir (0x200 bytes to sprite RAM 3800) is real work, not idle
static const uint16_t DORUNRUN_MAIN_IDLE_PC = 0x082d;
static const uint16_t DORUNRUN_SLAVE_IDLE_PC = 0x0224;
static const uint16_t DORUNRUN_RAM_SLAVE_IRQS = 0x8050 - 0x8000;  // slave RAM 8000-87ff
// credits (MAME RAM diff around coin and start): 1 = a credit waits for
// START. The attract demo plays the game: no separate game state byte.
static const uint16_t DORUNRUN_RAM_CREDITS = 0x200f - 0x2000;  // main RAM 2000-37ff

dorunrun::dorunrun()
  : docastle({dorunrun_main_rom_blob, dorunrun_slave_rom_blob, dorunrun_tiles_blob,
              dorunrun_sprites_blob, dorunrun_palette},
             Variant{DORUNRUN_MAP, ROT0, TILE_PENS_LOW_FRONT,
                     DORUNRUN_MAIN_IDLE_PC, 0, 0, 0,  // no main poll loop
                     DORUNRUN_SLAVE_IDLE_PC, DORUNRUN_RAM_SLAVE_IRQS,
                     DORUNRUN_RAM_CREDITS,
                     DORUNRUN_DSW1, DORUNRUN_DSW2, false}) {}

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
