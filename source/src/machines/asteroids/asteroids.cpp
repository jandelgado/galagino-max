#include "../../catalog.h"
#ifdef GAME_ASTEROIDS

#include "asteroids.h"
#include "asteroids_rom.h"
#include "asteroids_vrom.h"

// MAME asteroid_map beyond the board's part
enum : uint16_t {
  OUTLATCH = 0x3200,
  THUMP = 0x3a00,
  VROM = 0x5000, // 0x5000-0x57ff
  VROM_SIZE = 0x0800,
  ROM = 0x6800, // 0x6800-0x7fff
};
// zero page: players in the current game, 0 in attract (ROM 0x68de stores
// it when START1 is accepted)
static const uint16_t RAM_PLAYERS = 0x1c;

// START pressed: BUTTON_START with a COIN pin, else START reports as
// BUTTON_EXTRA (and a delayed virtual coin + start, see input.cpp)
static const unsigned int HYPERSPACE_KEYS = BUTTON_START | BUTTON_EXTRA | BUTTON_B;
// START inserts a coin outside a game, so FIRE confirms the initials
static const unsigned int INITIALS_KEYS = BUTTON_FIRE | BUTTON_B;

enum : uint8_t { OUTLATCH_LAMPS = 0x03, OUTLATCH_RAMSEL = 0x04 };

// "(C) ATARI 1979" is a vector ROM subroutine (DVG word 0x852) starting with
// LABS y=128 x=400 scale 0. Scale 1 doubles it, glyphs included, for the
// small panel; x 310 keeps its center (width 180 -> 360). Patches the
// unpacked copy in Arena, idempotent.
// Doubled so it stays readable on the small display and we don't forget
// which nice company brought this game to us.
static void enlarge_copyright(unsigned char *vrom) {
  static const uint16_t LABS_W1 = (0x853 - 0x800) * 2; // x + global scale
  if (vrom[LABS_W1] == 0x90 && vrom[LABS_W1 + 1] == 0x01) { // x=400, scale 0
    vrom[LABS_W1] = 0x36;     // x=310
    vrom[LABS_W1 + 1] = 0x11; // scale 1
  }
}

asteroids::asteroids()
  : asteroidsBoard({VROM, VROM_SIZE, ROM, RAM_PLAYERS, ASTEROIDS_DSW, 0, HYPERSPACE_KEYS,
                    INITIALS_KEYS}),
    asteroids_rom(asteroids_rom_blob),
    asteroids_vrom(asteroids_vrom_blob) {
  if (!native) { // HDMI: at its own size
    enlarge_copyright(const_cast<unsigned char *>(asteroids_vrom.data()));
  }
  attach(asteroids_rom.data(), asteroids_vrom.data());
}

void asteroids::reset() {
  lamps = 0;
  asteroidsBoard::reset();
}

void asteroids::gameWrite(uint16_t a, uint8_t v) {
  switch (a) {
    case OUTLATCH:
      setRamsel(v & OUTLATCH_RAMSEL);
      lamps = ~v & OUTLATCH_LAMPS;
      break;
    case THUMP: soundregs[AST_SND_THUMP] = v; break;
  }
}

#ifdef LED_PIN
// logo colors
static constexpr CRGB ASTEROIDS_LED_RED(0x880f15), ASTEROIDS_LED_ORANGE(0xa85a0e),
    ASTEROIDS_LED_YELLOW(0xfff200);

const CRGB asteroids::MENU_LEDS[NUM_LEDS] = {
    ASTEROIDS_LED_RED, ASTEROIDS_LED_ORANGE, ASTEROIDS_LED_YELLOW, ASTEROIDS_LED_YELLOW,
    ASTEROIDS_LED_YELLOW, ASTEROIDS_LED_ORANGE, ASTEROIDS_LED_RED};

void asteroids::gameLeds(CRGB *leds) {
  explosionLeds(leds, MENU_LEDS, ASTEROIDS_LED_YELLOW);
}
#endif

#endif // GAME_ASTEROIDS
