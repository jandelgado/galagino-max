#ifndef FLICKY_H
#define FLICKY_H

#include "../system1/system1.h"
#include "flicky_arena_plan.h"
#include "flicky_dipswitches.h"

// Flicky (Sega 1984), unencrypted 128k set flickys2
class flicky : public system1 {
public:
  flicky();

  uint8_t machineType() override { return MCH_FLICKY; }
  static const Logo &logo(void);

#ifdef LED_PIN
  static const CRGB MENU_LEDS[NUM_LEDS];
  void gameLeds(CRGB *leds) override;
#endif

  // system1's Z80 maps
  static constexpr uint32_t ARENA_EXTRA[] = { 1536 };
  static_assert(ARENA_EXTRA[0] == MAPS_BYTES, "update ARENA_EXTRA");
  static_assert(arenaExtrasKey(ARENA_EXTRA, sizeof(ARENA_EXTRA) / sizeof(uint32_t), false) ==
                    flicky_arena_extras_key, "ARENA_EXTRA changed: rerun romconv");

protected:
  uint8_t dswA() override { return FLICKY_SWA; }
  uint8_t dswB() override { return FLICKY_SWB; }
};

#endif
