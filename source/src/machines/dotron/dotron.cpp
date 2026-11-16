// ============================================================================
// machines/dotron/dotron.cpp
//
// Discs of Tron (Bally Midway 1983), MAME midway/mcr.cpp: the game's
// constants, controls and auto-aim on the MCR 91490 board (mcr_91490.h).
// ============================================================================
#include "../../catalog.h"
#ifdef GAME_DOTRON

#include "dotron.h"
#include "../../emulation/input.h"
#include "dotron_rom.h"
#include "dotron_snd_rom.h"
#include "dotron_tilemap.h"
#include "dotron_spritemap.h"
#include "dotron_ssio_prom.h"

// Frame wait loop: ld a,($e000) / out ($e0),a / cp 1 / jr c,$92b4 polls the
// flag the frame ISR sets, 13 + 11 + 7 + 12 cycles per pass. run_frame()
// charges a pass without stepping the Z80: 40-80 % of all main CPU time.
// CTC clocked every 64 cycles, not every instruction: saves 2-4 ms per frame
// on the ESP32. Timer IRQs (ch1, every 61440 cycles) shift by < 64 cycles.
const mcrBoard::Layout dotron::LAYOUT = {
    MAIN_CYCLES, SOUND_ROM_SIZE,
    /*wait_pc*/ 0x92b4, /*wait_flag*/ 0xe000, /*wait_cycles*/ 43, /*ctc_batch*/ 64};

// 512 tiles (code bit 9 wraps), 128 sprite codes, a variant per X and Y flip
const mcr91490::Video dotron::VIDEO = {MIRROR_X, 0x1ff, 128, 4};

// SSIO IP0 / IP2, active low
static const uint8_t IP0_COIN = 0x01, IP0_START = 0x04, IP0_THROW = 0x10;
static const uint8_t IP2_LEFT = 0x01, IP2_RIGHT = 0x02, IP2_UP = 0x04, IP2_DOWN = 0x08;
static const uint8_t IP2_AIM_DOWN = 0x10, IP2_AIM_UP = 0x20, IP2_DEFLECT = 0x40;
static const uint8_t IP1_DIAL_MASK = 0x7f, IP1_UNUSED = 0x80;
static const uint8_t DIAL_STEP = 4;  // dial counts per frame for L1/R1

dotron::dotron()
  : mcr91490(LAYOUT, VIDEO, dotron_ssio_duty_gain),
    dotron_rom(dotron_rom_blob), dotron_snd_rom(dotron_snd_rom_blob),
    dotron_tilemap(dotron_tilemap_blob), dotron_spritemap(dotron_spritemap_blob) {
  main_rom = dotron_rom.data();
  sound_rom = dotron_snd_rom.data();
  attachGfx(dotron_tilemap.data(), dotron_spritemap.data());
  // auto-aim patches the decompressed ROM copy in place (dotron_aim.h)
  aim.attach(const_cast<unsigned char *>(main_rom));
}

void dotron::reset() {
  mcr91490::reset();
  aim.restore();  // the boot ROM checksum must see the original code
  dial = 0;
}

// SSIO input ports 0-4 (mirror 0x18)
uint8_t dotron::read_input(uint8_t n) {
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
    if (keys & BUTTON_FIRE) {
      v &= ~IP0_THROW;
    }
    return v;
  case 1:
    return IP1_UNUSED | (dial & IP1_DIAL_MASK);
  case 2:
    if (keys & BUTTON_LEFT) {
      v &= ~IP2_LEFT;
    }
    if (keys & BUTTON_RIGHT) {
      v &= ~IP2_RIGHT;
    }
    if (keys & BUTTON_UP) {
      v &= ~IP2_UP;
    }
    if (keys & BUTTON_DOWN) {
      v &= ~IP2_DOWN;
    }
    if (keys & BUTTON_X) {
      v &= ~IP2_AIM_UP;
    }
    if (keys & BUTTON_Y) {
      v &= ~IP2_AIM_DOWN;
    }
    if (keys & BUTTON_B) {
      v &= ~IP2_DEFLECT;
    }
    return v | DOTRON_IP2_UPRIGHT;
  case 3:
    return DOTRON_IP3;
  default:
    return 0xff;
  }
}

void dotron::update_controls() {
  const unsigned int keys = input->buttons_get();
  if (keys & BUTTON_L1) {
    dial += DIAL_STEP;
  }
  if (keys & BUTTON_R1) {
    dial -= DIAL_STEP;
  }
  // game_started: first interrupt, after the boot ROM checksum
  aim.update(keys, game_started ? DotronAim::RUNNING : DotronAim::BOOTING);
}

#ifdef LED_PIN
// logo colors (quantized logos/dotron.png): dark blue, light blue, magenta, purple
static constexpr CRGB DOTRON_LED_BLUE(0x00008d), DOTRON_LED_LIGHT(0xc7dafe);
static constexpr CRGB DOTRON_LED_MAGENTA(0xbb006d), DOTRON_LED_PURPLE(0x7f0065);

const CRGB dotron::MENU_LEDS[NUM_LEDS] = {
    DOTRON_LED_BLUE, DOTRON_LED_LIGHT, DOTRON_LED_MAGENTA, DOTRON_LED_PURPLE,
    DOTRON_LED_MAGENTA, DOTRON_LED_LIGHT, DOTRON_LED_BLUE};

// magenta flash on each new sound command (throws, hits, derez)
void dotron::gameLeds(CRGB *leds) {
  ledSolidIf(leds, led_flash, DOTRON_LED_MAGENTA, MENU_LEDS);
}
#endif

#endif
