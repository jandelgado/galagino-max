#ifndef STARJACK_H
#define STARJACK_H

#include "../system1/system1.h"
#include "starjack_arena_plan.h"
#include "starjack_dipswitches.h"

// Star Jacker (Sega 1983), the first Sega System 1 game
class starjack : public system1 {
public:
  starjack();

  uint8_t machineType() override { return MCH_STARJACK; }
  bool useRowBlend() override { return true; }
  static const Logo &logo(void);

#ifdef LED_PIN
  static const CRGB MENU_LEDS[NUM_LEDS];
  void gameLeds(CRGB *leds) override;
#endif

  // system1's Z80 maps
  static constexpr uint32_t ARENA_EXTRA[] = { 1536 };
  static_assert(ARENA_EXTRA[0] == MAPS_BYTES, "update ARENA_EXTRA");
  static_assert(arenaExtrasKey(ARENA_EXTRA, sizeof(ARENA_EXTRA) / sizeof(uint32_t), false) ==
                    starjack_arena_extras_key, "ARENA_EXTRA changed: rerun romconv");

protected:
  uint8_t dswA() override { return STARJACK_SWA; }
  uint8_t dswB() override { return STARJACK_SWB; }
};

#endif
