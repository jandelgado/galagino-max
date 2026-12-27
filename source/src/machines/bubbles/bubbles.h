#ifndef BUBBLES_H
#define BUBBLES_H

#include "../williams/williams.h"
#include "../williams/bubbles_board.h"
#include "bubbles_rom.h"
#include "bubbles_logo.h"

// Bubbles (Williams 1982), MAME williams/williams.cpp, set bubbles.
class bubbles : public williams {
public:
  // Arena::alloc besides planned assets, read by romconv (romconv/romconv/plan/arena.py):
  // williams_rgb (256 colors, base ctor), board RAM and 2 scanout buffers (hw, any order)
  static constexpr uint32_t ARENA_EXTRA[] = { 512, 49920, 35040, 35040 };
  static constexpr bool ARENA_EXTRA_ANY_ORDER = true;  // hw(...) arguments
  static_assert(arenaExtrasKey(ARENA_EXTRA, sizeof(ARENA_EXTRA) / sizeof(uint32_t), ARENA_EXTRA_ANY_ORDER) ==
                bubbles_arena_extras_key, "ARENA_EXTRA changed: rerun romconv");
  static_assert(ARENA_EXTRA[0] == 256 * sizeof(uint16_t) &&
                (sizeof(void *) != 4 || ARENA_EXTRA[1] == sizeof(WilliamsBoard::Ram)) && ARENA_EXTRA[2] == Scanout::BUF_BYTES &&
                ARENA_EXTRA[3] == Scanout::BUF_BYTES, "update ARENA_EXTRA");

private:
  // ROM assets: mode and Arena block from romconv (<game>_arena_plan.h)
  bubbles_rom_main_asset bubbles_rom_main;
  bubbles_rom_sound_asset bubbles_rom_sound;
  const uint8_t *romMain, *romSound;
  BubblesBoard hw;

public:
  bubbles();
  uint8_t machineType() override { return MCH_BUBBLES; }
  static const Logo &logo() { return bubbles_logo; }
#ifdef LED_PIN
  static const CRGB MENU_LEDS[NUM_LEDS];
  void gameLeds(CRGB *leds) override;
#endif
};

#endif
