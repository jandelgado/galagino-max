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

// idle loops (ROM bytes, host PC profile), left only by an IRQ:
// main 0x0852 ei / jr $0852 (play and demo)
// main 0x0791 ei / jr $0791 (attract only), in the poll slot: ld a,$80 /
// ld ($2070),a right before it
// slave 0x0224 ei / ld hl,$8050 / ld a,(hl) / cp $08 / jr c,$0224 (IRQ count, 8 a
// frame), the docastle slave loop
// main 0x0050 ldir (sprite RAM copy) is real work, not idle
static const uint16_t JJACK_MAIN_IDLE_PC = 0x0852;
static const uint16_t JJACK_MAIN_POLL_PC = 0x0791;
static const uint16_t JJACK_RAM_MAIN_POLL = 0x2070 - 0x2000;  // main RAM 2000-37ff
static const uint8_t JJACK_MAIN_POLL_BIT = 0x80;
static const uint16_t JJACK_SLAVE_IDLE_PC = 0x0224;
static const uint16_t JJACK_RAM_SLAVE_IRQS = 0x8050 - 0x8000;  // slave RAM 8000-87ff
// credits (MAME RAM diff around coin and start): 1 = a credit waits for START
static const uint16_t JJACK_RAM_CREDITS = 0x2012 - 0x2000;

jjack::jjack()
  : docastle({jjack_main_rom_blob, jjack_slave_rom_blob, jjack_tiles_blob,
              jjack_sprites_blob, jjack_palette},
             Variant{DORUNRUN_MAP, ROT270, TILE_PENS_LOW_FRONT,
                     JJACK_MAIN_IDLE_PC, JJACK_MAIN_POLL_PC, JJACK_RAM_MAIN_POLL,
                     JJACK_MAIN_POLL_BIT,
                     JJACK_SLAVE_IDLE_PC, JJACK_RAM_SLAVE_IRQS,
                     JJACK_RAM_CREDITS,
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
