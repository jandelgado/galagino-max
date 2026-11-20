#include "../../catalog.h"
#ifdef GAME_POLEPOS

#include "polepos.h"
#include "polepos_dipswitches.h"
#include "polepos_rom_z80.h"
#include "polepos_rom_sub1.h"
#include "polepos_rom_sub2.h"
#include "polepos_gfx.h"
#include "polepos_road.h"
#include "polepos_colors.h"
#include "polepos_sound_roms.h"
#include "polepos_wavetable.h"

// Z80 mailbox poll at 00b1 call $0278 / 00b4 jr $00b1 (ROM disassembly);
// gear in Z8002 8226 (found by RAM diff of a low and a high gear race): the
// lever's in a race, the demo car's in the attract
static const PoleposGame POLEPOS_GAME = {0x00b1, 0x00b4, 0x226 / 2, false, POLEPOS_DSWA, POLEPOS_DSWB, 0,
                                         POLEPOS_DSWB_DEMO_OFF};
static const uint16_t POLEPOS_CHARS = 0xff;   // 256 alpha and background chars

polepos::polepos()
  : poleposBoard(POLEPOS_GAME), polepos_rom_z80(polepos_rom_z80_blob), polepos_rom_sub1(polepos_rom_sub1_blob),
    polepos_rom_sub2(polepos_rom_sub2_blob), polepos_alpha_tiles(polepos_alpha_tiles_blob),
    polepos_bg_tiles(polepos_bg_tiles_blob), polepos_sprites16(polepos_sprites16_blob),
    polepos_sprites32(polepos_sprites32_blob), polepos_road(polepos_road_blob),
    polepos_scale(polepos_scale_blob), polepos_alpha_colors(polepos_alpha_colors_blob),
    polepos_bg_colors(polepos_bg_colors_blob), polepos_sprite_colors(polepos_sprite_colors_blob),
    polepos_road_colors(polepos_road_colors_blob), polepos_opaque(polepos_opaque_blob),
    polepos_vpos(polepos_vpos_blob), polepos_engine(polepos_engine_blob), polepos_voice(polepos_voice_blob) {
  attach(PoleposRoms{
      polepos_rom_z80.data(),
      {polepos_rom_sub1.data(), polepos_rom_sub2.data()},
      {(uint16_t)polepos_rom_sub1.size(), (uint16_t)polepos_rom_sub2.size()},
      polepos_video::Roms{polepos_alpha_tiles.data(), polepos_bg_tiles.data(), polepos_sprites16.data(),
                          polepos_sprites32.data(), (uint16_t)polepos_sprites32.size(), POLEPOS_CHARS,
                          polepos_road.data(), polepos_scale.data(), polepos_alpha_colors.data(),
                          polepos_bg_colors.data(), polepos_sprite_colors.data(), polepos_road_colors.data(),
                          polepos_opaque.data(), polepos_vpos.data()},
      polepos_wavetable, polepos_engine.data(), polepos_voice.data(), (uint16_t)polepos_voice.size()});
}

#ifdef LED_PIN
// from logos/polepos.png: red and orange letters, blue shadow
static constexpr CRGB POLEPOS_LED_RED = CRGB(0xff1f43);
static constexpr CRGB POLEPOS_LED_ORANGE = CRGB(0xff7000);
static constexpr CRGB POLEPOS_LED_BLUE = CRGB(0x1f70e0);

const CRGB polepos::MENU_LEDS[NUM_LEDS] = {
    POLEPOS_LED_BLUE, POLEPOS_LED_ORANGE, POLEPOS_LED_RED, POLEPOS_LED_RED,
    POLEPOS_LED_RED, POLEPOS_LED_ORANGE, POLEPOS_LED_BLUE};

// gas (FIRE): an orange dot with a red trail runs over blue, a step every
// 6 frames in low gear, every 2 in high; else the menu colors
static constexpr LedDotFx GAS_LOW = {6, LedPath::WRAP_TRAIL, POLEPOS_LED_ORANGE, POLEPOS_LED_RED,
                                     {POLEPOS_LED_BLUE, POLEPOS_LED_BLUE, POLEPOS_LED_BLUE, POLEPOS_LED_BLUE,
                                      POLEPOS_LED_BLUE, POLEPOS_LED_BLUE, POLEPOS_LED_BLUE}};
static constexpr LedDotFx GAS_HIGH = {2, LedPath::WRAP_TRAIL, POLEPOS_LED_ORANGE, POLEPOS_LED_RED,
                                      {POLEPOS_LED_BLUE, POLEPOS_LED_BLUE, POLEPOS_LED_BLUE, POLEPOS_LED_BLUE,
                                       POLEPOS_LED_BLUE, POLEPOS_LED_BLUE, POLEPOS_LED_BLUE}};

void polepos::gameLeds(CRGB *leds) {
  if (!(input->buttons_get() & BUTTON_FIRE)) {
    ledShow(leds, MENU_LEDS);
    return;
  }
  ledDot(leds, led_state, controls.high ? GAS_HIGH : GAS_LOW);
}
#endif

#endif // GAME_POLEPOS
