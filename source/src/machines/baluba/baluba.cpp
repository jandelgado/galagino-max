#include "../../catalog.h"
#ifdef GAME_BALUBA

#include "baluba.h"
#include "baluba_dipswitches.h"
#include "baluba_logo.h"
#include "baluba_bg1_tiles.h"
#include "baluba_bg2_tiles.h"
#include "baluba_bg3_tiles.h"
#include "baluba_fg_tiles.h"
#include "baluba_sprites.h"
#include "baluba_main_cpu_rom.h"
#include "baluba_sub_cpu_rom.h"

baluba::baluba() : starforce(Roms{
  baluba_main_cpu_rom_blob, baluba_sub_cpu_rom_blob, baluba_fg_tilemap_blob,
  baluba_bg1_tilemap_blob, baluba_bg2_tilemap_blob, baluba_bg3_tilemap_blob,
  baluba_sprites_16x16_blob,
}) { }

uint8_t baluba::dsw1() {
  return BALUBA_DSW1;
}

uint8_t baluba::dsw2() {
  return BALUBA_DSW2;
}

const Logo &baluba::logo(void) {
  return baluba_logo;
}

#ifdef LED_PIN
// colors taken from the logo
static constexpr CRGB BALUBA_OLIVE = CRGB(0x666600);
static constexpr CRGB BALUBA_KHAKI = CRGB(0xbbbb77);
static constexpr CRGB BALUBA_GREEN = CRGB(0x77ff77);
static constexpr CRGB BALUBA_CREAM = CRGB(0xffffbb);

// light running back and forth over the olive base
void baluba::gameLeds(CRGB *leds) {
  static constexpr LedDotFx DOT = {33, LedPath::BOUNCE, BALUBA_GREEN, LED_BLACK,
                                   {BALUBA_OLIVE, BALUBA_OLIVE, BALUBA_OLIVE, BALUBA_OLIVE,
                                    BALUBA_OLIVE, BALUBA_OLIVE, BALUBA_OLIVE}};
  ledDot(leds, led_state, DOT);
}

const CRGB baluba::MENU_LEDS[NUM_LEDS] = {
  BALUBA_OLIVE, BALUBA_KHAKI, BALUBA_GREEN, BALUBA_CREAM,
  BALUBA_GREEN, BALUBA_KHAKI, BALUBA_OLIVE
};
#endif

#endif // GAME_BALUBA
