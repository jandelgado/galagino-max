#include "../../catalog.h"
#if defined(GAME_DIGDUG2) || defined(GAME_MOTOS)

#include "digdug2.h"

namespace {

constexpr uint8_t IN_BUTTON2 = 0x01;   // DSW0 port, active low
constexpr uint8_t DSW0_PORT = 3;

// START button: BUTTON_START with a COIN pin (EXTRA is then COIN) or the
// galagino controller, else START itself reports as BUTTON_EXTRA
#ifdef INPUT_START_BUTTON
constexpr unsigned int START_KEY = BUTTON_START;
#else
constexpr unsigned int START_KEY = BUTTON_EXTRA;
#endif

// BUTTON1 pumps, BUTTON2 drills. GPIO set has one action button, so START
// doubles as the drill (as system1 Regulus bomb); the controller adds B/Y/R1.
constexpr unsigned int DRILL_KEYS = BUTTON_B | BUTTON_Y | BUTTON_R1 | START_KEY;

}  // namespace

digdug2::digdug2()
    : digdug2(Game{digdug2_rom_main_blob, digdug2_rom_sub_blob, digdug2_tilemap_blob,
                   digdug2_sprites_blob, digdug2_colormap_sprites_blob, digdug2_colormap_tiles,
                   digdug2_colormap_tiles_prio, digdug2_wavetable, IO_58XX}) {}

// wait loops (MAME dasm of digdug2; motos never reaches these PCs):
//   main 80c1 LDA $1000 / BEQ $80c1
//   sub  e381 LDA <$a1  / BEQ $e381   (shared RAM, written by the main CPU)
digdug2::digdug2(const Game &g)
    : namcoSuperPacBoard(Board{g.romMain, g.romSub, g.tilemap, g.sprites, g.colormapSprites,
                               g.cmapTiles, g.cmapPrio, g.wavetable, 0x8000, 0x0F, 0xFF, g.chip0,
                               IO_56XX, STICK_4WAY, DIGDUG2_DSW0, DIGDUG2_DSW1, DIGDUG2_DSW2, 0,
                               {0x80C1, 0x1000, EXTENDED}, {0xE381, 0xA1, DIRECT}}) {}

uint8_t digdug2::dipPort(uint8_t port) {
  uint8_t v = namcoSuperPacBoard::dipPort(port);
  if (port != DSW0_PORT) {
    return v;
  }

  drill_active = (input->buttons_get() & DRILL_KEYS) != 0;
  if (drill_active) {
    v &= ~IN_BUTTON2;
  }
  return v;
}

// ============================================================================
// LEDs: colors from logos/digdug2.png
// ============================================================================

#ifdef LED_PIN
namespace {
static constexpr CRGB LED_DD2_BLUE  = CRGB(0x242799);
static constexpr CRGB LED_DD2_RED   = CRGB(0xcb264a);
static constexpr CRGB LED_DD2_WHITE = CRGB(0xdcd4e3);
} // namespace

const CRGB digdug2::MENU_LEDS[NUM_LEDS] = {
  LED_DD2_BLUE, LED_DD2_RED, LED_DD2_WHITE, LED_DD2_WHITE,
  LED_DD2_WHITE, LED_DD2_RED, LED_DD2_BLUE
};

// drill (jackhammer) lights the strip white, else the menu gradient
void digdug2::gameLeds(CRGB *leds) {
  ledSolidIf(leds, drill_active, LED_DD2_WHITE, MENU_LEDS);
}
#endif

#endif // digdug2 games
