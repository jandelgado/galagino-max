#include "../../catalog.h"
#ifdef GAME_POLEPOS2

#include "polepos2.h"
#include "polepos2_dipswitches.h"
#include "polepos2_rom_z80.h"
#include "polepos2_rom_sub1.h"
#include "polepos2_rom_sub2.h"
#include "polepos2_gfx.h"
#include "polepos2_road.h"
#include "polepos2_colors.h"
#include "polepos2_sound_roms.h"
#include "polepos2_wavetable.h"

// Z80 mailbox poll at 00b5 call $0280 / 00b8 jr $00b5 (the Pole Position
// loop, moved by 4 bytes); gear in Z8002 8226 as on Pole Position (MAME
// race: 10 in low, 5 in high gear)
static const PoleposGame POLEPOS2_GAME = {0x00b5, 0x00b8, 0x226 / 2, true, POLEPOS2_DSWA, POLEPOS2_DSWB,
                                          POLEPOS2_DSWA_DEMO_OFF, 0};
static const uint16_t POLEPOS2_CHARS = 0x1ff;   // 512 alpha and background chars

polepos2::polepos2()
  : poleposBoard(POLEPOS2_GAME), polepos2_rom_z80(polepos2_rom_z80_blob),
    polepos2_rom_sub1(polepos2_rom_sub1_blob), polepos2_rom_sub2(polepos2_rom_sub2_blob),
    polepos2_alpha_tiles(polepos2_alpha_tiles_blob), polepos2_bg_tiles(polepos2_bg_tiles_blob),
    polepos2_sprites16(polepos2_sprites16_blob), polepos2_sprites32(polepos2_sprites32_blob),
    polepos2_road(polepos2_road_blob), polepos2_scale(polepos2_scale_blob),
    polepos2_alpha_colors(polepos2_alpha_colors_blob), polepos2_bg_colors(polepos2_bg_colors_blob),
    polepos2_sprite_colors(polepos2_sprite_colors_blob), polepos2_road_colors(polepos2_road_colors_blob),
    polepos2_opaque(polepos2_opaque_blob), polepos2_vpos(polepos2_vpos_blob), polepos2_engine(polepos2_engine_blob),
    polepos2_voice(polepos2_voice_blob) {
  attach(PoleposRoms{
      polepos2_rom_z80.data(),
      {polepos2_rom_sub1.data(), polepos2_rom_sub2.data()},
      {(uint16_t)polepos2_rom_sub1.size(), (uint16_t)polepos2_rom_sub2.size()},
      polepos_video::Roms{polepos2_alpha_tiles.data(), polepos2_bg_tiles.data(), polepos2_sprites16.data(),
                          polepos2_sprites32.data(), (uint16_t)polepos2_sprites32.size(), POLEPOS2_CHARS,
                          polepos2_road.data(), polepos2_scale.data(), polepos2_alpha_colors.data(),
                          polepos2_bg_colors.data(), polepos2_sprite_colors.data(), polepos2_road_colors.data(),
                          polepos2_opaque.data(), polepos2_vpos.data()},
      polepos2_wavetable, polepos2_engine.data(), polepos2_voice.data(), (uint16_t)polepos2_voice.size()});
}

#ifdef LED_PIN
// from logos/polepos2.png: orange and red letters, cyan shadow
static constexpr CRGB POLEPOS2_LED_ORANGE = CRGB(0xff8f00);
static constexpr CRGB POLEPOS2_LED_RED = CRGB(0xff0000);
static constexpr CRGB POLEPOS2_LED_CYAN = CRGB(0x00d2d2);

const CRGB polepos2::MENU_LEDS[NUM_LEDS] = {
    POLEPOS2_LED_CYAN, POLEPOS2_LED_ORANGE, POLEPOS2_LED_RED, POLEPOS2_LED_RED,
    POLEPOS2_LED_RED, POLEPOS2_LED_ORANGE, POLEPOS2_LED_CYAN};

// gas (FIRE): an orange dot with a red trail runs over cyan, a step every
// 6 frames in low gear, every 2 in high; else the menu colors (as polepos)
static constexpr LedDotFx GAS_LOW = {6, LedPath::WRAP_TRAIL, POLEPOS2_LED_ORANGE, POLEPOS2_LED_RED,
                                     {POLEPOS2_LED_CYAN, POLEPOS2_LED_CYAN, POLEPOS2_LED_CYAN, POLEPOS2_LED_CYAN,
                                      POLEPOS2_LED_CYAN, POLEPOS2_LED_CYAN, POLEPOS2_LED_CYAN}};
static constexpr LedDotFx GAS_HIGH = {2, LedPath::WRAP_TRAIL, POLEPOS2_LED_ORANGE, POLEPOS2_LED_RED,
                                      {POLEPOS2_LED_CYAN, POLEPOS2_LED_CYAN, POLEPOS2_LED_CYAN, POLEPOS2_LED_CYAN,
                                       POLEPOS2_LED_CYAN, POLEPOS2_LED_CYAN, POLEPOS2_LED_CYAN}};

void polepos2::gameLeds(CRGB *leds) {
  if (!(input->buttons_get() & BUTTON_FIRE)) {
    ledShow(leds, MENU_LEDS);
    return;
  }
  ledDot(leds, led_state, controls.high ? GAS_HIGH : GAS_LOW);
}
#endif

#endif // GAME_POLEPOS2
