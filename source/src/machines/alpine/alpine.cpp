#include "../../catalog.h"
#ifdef GAME_ALPINE

#include "alpine.h"
#include "alpine_dipswitches.h"
#include "alpine_logo.h"
#include "alpine_main_rom.h"
#include "alpine_sound_rom.h"
#include "alpine_gfx_rom.h"
#include "alpine_draw_order.h"

// IN1 active low
static constexpr uint8_t ALPINE_IN1_LEFT = 0x01, ALPINE_IN1_RIGHT = 0x02, ALPINE_IN1_FAST = 0x10;
// IN2: coins active high, starts active low, b1-4 protection
static constexpr uint8_t ALPINE_IN2_COIN1 = 0x20, ALPINE_IN2_START1 = 0x40, ALPINE_IN2_START2 = 0x80;

alpine::alpine()
  : elevator(alpine_main_rom_blob, alpine_sound_rom_blob, alpine_gfx_rom_blob,
             alpine_draw_order_blob,
             Variant{0, 0, 0, 0, 0, ALPINE_DSW1, ALPINE_DSW2, ALPINE_DSW3, ROT270, JUMP_NONE,
                     COLLISION}) { }

const Logo &alpine::logo(void) {
  return alpine_logo;
}

// IN0: the cocktail player
uint8_t alpine::in0(void) {
  return 0xff;
}

uint8_t alpine::in1(void) {
  const unsigned int keys = input->buttons_get();
  uint8_t v = 0xff;
  if (keys & BUTTON_LEFT) { v &= ~ALPINE_IN1_LEFT; }
  if (keys & BUTTON_RIGHT) { v &= ~ALPINE_IN1_RIGHT; }
  if (keys & (BUTTON_FIRE | BUTTON_A)) { v &= ~ALPINE_IN1_FAST; }
  return v;
}

uint8_t alpine::in2(void) {
  const unsigned int keys = input->buttons_get();
  uint8_t v = ALPINE_IN2_START1 | ALPINE_IN2_START2 | protection;
  if (keys & BUTTON_COIN) { v |= ALPINE_IN2_COIN1; }
  if (keys & BUTTON_START) { v &= ~ALPINE_IN2_START1; }
  return v;
}

// MAME alpine_protection_w (taitosj_m.cpp)
void alpine::wrProtection(uint8_t Value) {
  switch (Value) {
    case 0x05: protection = 0x18; return;
    case 0x07: case 0x0c: case 0x0f: protection = 0x00; return;
    case 0x16: protection = 0x08; return;
    case 0x1d: protection = 0x18; return;
  }
  protection = Value;
}

#ifdef LED_PIN
// logo colors (logos/alpine.png): white letters
static constexpr CRGB ALPINE_LED_WHITE(0xffffff), ALPINE_LED_DARK(0x303030);

const CRGB alpine::MENU_LEDS[NUM_LEDS] = {
    ALPINE_LED_DARK, ALPINE_LED_WHITE, ALPINE_LED_WHITE, ALPINE_LED_WHITE,
    ALPINE_LED_WHITE, ALPINE_LED_WHITE, ALPINE_LED_DARK};

// bright while FIRE ("Fast") is held
void alpine::gameLeds(CRGB *leds) {
  ledSolidIf(leds, input->buttons_get() & BUTTON_FIRE, ALPINE_LED_WHITE, MENU_LEDS);
}
#endif

#endif
