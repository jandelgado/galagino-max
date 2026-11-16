#ifndef DEFENDER_H
#define DEFENDER_H

#include "../williams/williams.h"
#include "../williams/defender_board.h"
#include "defender_rom.h"
#include "defender_logo.h"

// Defender (Williams 1980), MAME williams/williams.cpp, set defender.
class defender : public williams {
public:
  // Arena::alloc besides planned assets, read by romconv (romconv/romconv/plan/arena.py):
  // williams_rgb (256 colors, base ctor), board RAM and 2 scanout buffers (hw, any order)
  static constexpr uint32_t ARENA_EXTRA[] = { 512, 49920, 35040, 35040 };
  static constexpr bool ARENA_EXTRA_ANY_ORDER = true;  // hw(...) arguments
  static_assert(arenaExtrasKey(ARENA_EXTRA, sizeof(ARENA_EXTRA) / sizeof(uint32_t), ARENA_EXTRA_ANY_ORDER) ==
                defender_arena_extras_key, "ARENA_EXTRA changed: rerun romconv");
  static_assert(ARENA_EXTRA[0] == 256 * sizeof(uint16_t) &&
                (sizeof(void *) != 4 || ARENA_EXTRA[1] == sizeof(WilliamsBoard::Ram)) && ARENA_EXTRA[2] == Scanout::BUF_BYTES &&
                ARENA_EXTRA[3] == Scanout::BUF_BYTES, "update ARENA_EXTRA");

private:
  // ROM assets: mode and Arena block from romconv (<game>_arena_plan.h)
  defender_rom_main_asset defender_rom_main;
  defender_rom_banked_asset defender_rom_banked;
  defender_rom_sound_asset defender_rom_sound;
  const uint8_t *romMain, *romBanked, *romSound;
  DefenderBoard hw;

public:
  defender();
  uint8_t machineType() override { return MCH_DEFENDER; }
  static const Logo &logo() { return defender_logo; }
#ifdef LED_PIN
  static const CRGB MENU_LEDS[NUM_LEDS];
  void gameLeds(CRGB *leds) override;
#endif
};

#endif
