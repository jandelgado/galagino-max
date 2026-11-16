// ============================================================================
// machines/tapper/tapper.cpp
//
// Tapper (Bally Midway 1983), MAME midway/mcr.cpp: the game's constants
// and controls on the MCR 91490 board (mcr_91490.h).
// ============================================================================
#include "../../catalog.h"
#ifdef GAME_TAPPER

#include "tapper.h"
#include "../../emulation/input.h"
#include "tapper_rom.h"
#include "tapper_snd_rom.h"
#include "tapper_tilemap.h"
#include "tapper_spritemap.h"
#include "tapper_ssio_prom.h"

// Frame wait loop: ld a,($e16c) / cp 1 / jr c,$60e8 polls the flag the
// frame ISR sets, 13 + 7 + 12 cycles per pass. run_frame() charges a pass
// without stepping the Z80: ~80 % of all main CPU time in attract.
// CTC clocked every 64 cycles, not every instruction: saves 2-4 ms per frame
// on the ESP32. Timer IRQs (ch1, every 61440 cycles) shift by < 64 cycles.
const mcrBoard::Layout tapper::LAYOUT = {
    MAIN_CYCLES, SOUND_ROM_SIZE,
    /*wait_pc*/ 0x60e8, /*wait_flag*/ 0xe16c, /*wait_cycles*/ 32, /*ctc_batch*/ 64};

// 1024 tiles, 256 sprite codes, a variant per X flip
const mcr91490::Video tapper::VIDEO = {MIRROR_NONE, 0x3ff, 256, 2};

// SSIO IP0 / IP1, active low
static const uint8_t IP0_COIN = 0x01, IP0_START = 0x04;
static const uint8_t IP1_RIGHT = 0x01, IP1_LEFT = 0x02, IP1_DOWN = 0x04, IP1_UP = 0x08;
static const uint8_t IP1_TAP = 0x10;

tapper::tapper()
  : mcr91490(LAYOUT, VIDEO, tapper_ssio_duty_gain),
    tapper_rom(tapper_rom_blob), tapper_snd_rom(tapper_snd_rom_blob),
    tapper_tilemap(tapper_tilemap_blob), tapper_spritemap(tapper_spritemap_blob) {
  main_rom = tapper_rom.data();
  sound_rom = tapper_snd_rom.data();
  attachGfx(tapper_tilemap.data(), tapper_spritemap.data());
}

void tapper::reset() {
  mcr91490::reset();
  // MAME's Z80 resets IX/IY to 0xffff (this core: 0). Boot code at 0x01ac
  // returns early only if B (0) differs from the IX high byte; else it runs
  // off into data.
  cpu[0].IX.W = 0xffff;
  cpu[0].IY.W = 0xffff;
}

// SSIO input ports 0-4 (mirror 0x18)
uint8_t tapper::read_input(uint8_t n) {
  const unsigned int keys = input->buttons_get();
  uint8_t v = 0xff;
  switch (n) {
  case 0:
    if (keys & BUTTON_COIN) {
      v &= ~IP0_COIN;
    }
    if (keys & BUTTON_START) {
      v &= ~IP0_START;
    }
    return v;
  case 1:
    if (keys & BUTTON_RIGHT) {
      v &= ~IP1_RIGHT;
    }
    if (keys & BUTTON_LEFT) {
      v &= ~IP1_LEFT;
    }
    if (keys & BUTTON_DOWN) {
      v &= ~IP1_DOWN;
    }
    if (keys & BUTTON_UP) {
      v &= ~IP1_UP;
    }
    if (keys & BUTTON_FIRE) {
      v &= ~IP1_TAP;
    }
    return v;
  case 3:
    return TAPPER_IP3 | (input->demoSoundsOff() ? TAPPER_IP3_DEMO_OFF : 0);
  default:
    return 0xff;
  }
}

#ifdef LED_PIN
// logo colors (quantized logos/tapper.png): red, orange, foam, dark orange
static constexpr CRGB TAPPER_LED_RED(0x920000), TAPPER_LED_ORANGE(0xfd940e);
static constexpr CRGB TAPPER_LED_FOAM(0xfbead4), TAPPER_LED_DARK(0xcd5a20);

const CRGB tapper::MENU_LEDS[NUM_LEDS] = {
    TAPPER_LED_RED, TAPPER_LED_DARK, TAPPER_LED_ORANGE, TAPPER_LED_FOAM,
    TAPPER_LED_ORANGE, TAPPER_LED_DARK, TAPPER_LED_RED};

// orange flash on each new sound command (mugs, customers, misses)
void tapper::gameLeds(CRGB *leds) {
  ledSolidIf(leds, led_flash, TAPPER_LED_ORANGE, MENU_LEDS);
}
#endif

#endif
