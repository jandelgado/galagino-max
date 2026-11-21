#include "../../catalog.h"
#ifdef GAME_BIOATACK

#include "bioatack.h"
#include "bioatack_dipswitches.h"
#include "bioatack_logo.h"
#include "bioatack_main_rom.h"
#include "bioatack_sound_rom.h"
#include "bioatack_gfx_rom.h"
#include "bioatack_draw_order.h"

// IN2: b0-3 unused (high), coins active high, starts active low
static constexpr uint8_t BIOATACK_IN2_IDLE = 0xcf;
static constexpr uint8_t BIOATACK_IN2_COIN1 = 0x20, BIOATACK_IN2_START1 = 0x40;

bioatack::bioatack()
  : elevator(bioatack_main_rom_blob, bioatack_sound_rom_blob, bioatack_gfx_rom_blob,
             bioatack_draw_order_blob,
             Variant{0, 0, 0, 0, 0, BIOATACK_DSW1, BIOATACK_DSW2, BIOATACK_DSW3, ROT270,
                     JUMP_NONE, COLLISION}) { }

const Logo &bioatack::logo(void) {
  return bioatack_logo;
}

uint8_t bioatack::in2(void) {
  const unsigned int keys = input->buttons_get();
  uint8_t v = BIOATACK_IN2_IDLE;
  if (keys & BUTTON_COIN) { v |= BIOATACK_IN2_COIN1; }
  if (keys & BUTTON_START) { v &= ~BIOATACK_IN2_START1; }
  return v;
}

// IN3: coin 3 active low (MAME COMMON_IN3(IP_ACTIVE_LOW)), not wired
uint8_t bioatack::in3(void) {
  return 0xff;
}

#ifdef LED_PIN
// logo colors (logos/bioatack.png): cyan BIO, yellow dash, red ATTACK
static constexpr CRGB BIOATACK_LED_CYAN(0x008080), BIOATACK_LED_YELLOW(0x808000),
    BIOATACK_LED_RED(0x800000);

const CRGB bioatack::MENU_LEDS[NUM_LEDS] = {
    BIOATACK_LED_CYAN, BIOATACK_LED_CYAN, BIOATACK_LED_CYAN, BIOATACK_LED_YELLOW,
    BIOATACK_LED_RED, BIOATACK_LED_RED, BIOATACK_LED_RED};

// solid red while FIRE is held
void bioatack::gameLeds(CRGB *leds) {
  ledSolidIf(leds, input->buttons_get() & BUTTON_FIRE, BIOATACK_LED_RED, MENU_LEDS);
}
#endif

#endif
