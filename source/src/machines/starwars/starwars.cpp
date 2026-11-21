#include "../../catalog.h"
#ifdef GAME_STARWARS

#include "starwars.h"
#include "starwars_dipswitches.h"
#include "starwars_rom.h"
#include "starwars_vrom.h"
#include "starwars_srom.h"
#include "starwars_mproms.h"

// main ROM asset: 0x6000-0xffff (bank page 0 at 0x6000), then bank page 1
enum : uint16_t { BANK = 0x6000, FIXED = 0x8000, BANK1_OFS = 0xa000 };

// Loops that spin until an IRQ handler changes a RAM flag (MAME speedup
// hack): only an IRQ ends them, so the CPU clock skips ahead.
//   main  0x6005 LDX;LDD;LDA;TFR A,DP;LSR <$3D;BCC  until 0x483d bit 0 set
//   main  0x6032 LDA <$3F;BMI                       until 0x483f bit 7 clear
//   sound 0x7d4c see starwars_board.cpp
// Both main loops are in bank page 0.

// NVRAM block 2 (nibbles 0x34-0x8f, ROM table 0xc7b6) starts with the
// yoke calibration (min, gain per axis) the game self-tunes from yoke
// extremes. Erased NVRAM loads the defaults, off center by ~48 px until
// both extremes are held. A zeroed block, like a played cabinet, centers
// within ~6 px. Checksum: 1 + nibble sum (end-around carry).
enum : uint8_t { NV_CAL_BLOCK = 0x34, NV_CAL_SIZE = 0x5c, NV_CAL_SUM_LO = 0x8f };

starwars::starwars()
  : starwars_rom(starwars_rom_blob),
    starwars_vrom(starwars_vrom_blob),
    starwars_srom(starwars_srom_blob),
    starwars_mproms(starwars_mproms_blob) {
  rom = starwars_rom.data();
  const uint8_t *srom = starwars_srom.data();
  attach({starwars_vrom.data(), srom, srom, starwars_mproms.data(), STARWARS_DSW0, STARWARS_DSW1,
          {0x6005, 0x6032, 0x3d, 0x3f, true, 0x7d4c}}); // idle loops, see above
}

void starwars::reset() {
  starwarsBoard::reset();
  memset(nvram + NV_CAL_BLOCK, 0, NV_CAL_SIZE);
  nvram[NV_CAL_SUM_LO] = 1;
}

void starwars::map_main_rom(bool bank) {
  main_map().mapRead(BANK, FIXED - 1, rom + (bank ? BANK1_OFS : 0));
  main_map().mapRead(FIXED, 0xffff, rom + (FIXED - BANK));
}

#ifdef LED_PIN
// logo yellows; the cabinet button lamps light the middle LEDs
static constexpr CRGB STARWARS_LED_DARK(0x7d670f), STARWARS_LED_MID(0xd8b31a),
    STARWARS_LED_BRIGHT(0xfedd20);
static const uint8_t LED_MIDDLE = NUM_LEDS / 2;

const CRGB starwars::MENU_LEDS[NUM_LEDS] = {
    STARWARS_LED_DARK, STARWARS_LED_MID, STARWARS_LED_BRIGHT, STARWARS_LED_BRIGHT,
    STARWARS_LED_BRIGHT, STARWARS_LED_MID, STARWARS_LED_DARK};

// The trigger lamp (LED 1, active low, blinks in attract) lights the
// middle LED white.
void starwars::gameLeds(CRGB *leds) {
  ledShow(leds, MENU_LEDS);
  if (trigger_lamp()) {
    leds[LED_MIDDLE] = CRGB::White;
  }
}
#endif

#endif // GAME_STARWARS
