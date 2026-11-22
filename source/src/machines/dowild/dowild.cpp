// ============================================================================
// machines/dowild/dowild.cpp
//
// Mr. Do's Wild Ride (Universal 1984) on the docastle board class.
// ============================================================================
#include "../../catalog.h"
#ifdef GAME_DOWILD

#include "dowild.h"
#include "dowild_dipswitches.h"
#include "dowild_main_rom.h"
#include "dowild_slave_rom.h"
#include "dowild_tiles.h"
#include "dowild_sprites.h"
#include "dowild_palette.h"

// idle loops (ROM bytes, host PC profile), left only by an IRQ:
// main 0x4067 ei / jr $4067
// slave 0x0224 ei / ld hl,$8050 / ld a,(hl) / cp $08 / jr c,$0224 (IRQ count, 8 a
// frame), the docastle slave loop, same code as dorunrun
// main 0x0050 ldir (sprite RAM copy) is real work, not idle
static const uint16_t DOWILD_MAIN_IDLE_PC = 0x4067;
static const uint16_t DOWILD_SLAVE_IDLE_PC = 0x0224;
static const uint16_t DOWILD_RAM_SLAVE_IRQS = 0x8050 - 0x8000;  // slave RAM 8000-87ff
// credits (host RAM diff around coin and start): 1 = a credit waits for START
static const uint16_t DOWILD_RAM_CREDITS = 0x2012 - 0x2000;  // main RAM 2000-37ff

dowild::dowild()
  : docastle({dowild_main_rom_blob, dowild_slave_rom_blob, dowild_tiles_blob,
              dowild_sprites_blob, dowild_palette},
             Variant{DORUNRUN_MAP, ROT0, TILE_PENS_LOW_FRONT,
                     DOWILD_MAIN_IDLE_PC, 0, 0, 0,  // no main poll loop
                     DOWILD_SLAVE_IDLE_PC, DOWILD_RAM_SLAVE_IRQS,
                     DOWILD_RAM_CREDITS,
                     DOWILD_DSW1, DOWILD_DSW2, true}) {}  // true: START is BUTTON2

#ifdef LED_PIN
// logo colors (quantized logos/dowild.png): pink, blue, orange
static constexpr CRGB DOWILD_LED_PINK(0xff4ba1), DOWILD_LED_BLUE(0x4387b3);
static constexpr CRGB DOWILD_LED_ORANGE(0xf38d00);

const CRGB dowild::MENU_LEDS[NUM_LEDS] = {
    DOWILD_LED_PINK, DOWILD_LED_BLUE, DOWILD_LED_ORANGE, DOWILD_LED_ORANGE,
    DOWILD_LED_ORANGE, DOWILD_LED_BLUE, DOWILD_LED_PINK};

// blinks orange while a credit waits for START
void dowild::gameLeds(CRGB *leds) {
  creditBlink(leds, MENU_LEDS, DOWILD_LED_ORANGE);
}
#endif

#endif
