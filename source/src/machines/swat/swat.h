#ifndef SWAT_H
#define SWAT_H

#include "../system1/system1.h"
#include "swat_arena_plan.h"
#include "swat_dipswitches.h"

// SWAT (Coreland / Sega 1984), 315-5048 encrypted main CPU
class swat : public system1 {
public:
  swat();

  uint8_t machineType() override { return MCH_SWAT; }
  static const Logo &logo(void);

#ifdef LED_PIN
  static const CRGB MENU_LEDS[NUM_LEDS];
  void gameLeds(CRGB *leds) override;
#endif

  // system1's Z80 maps
  static constexpr uint32_t ARENA_EXTRA[] = { 1536 };
  static_assert(ARENA_EXTRA[0] == MAPS_BYTES, "update ARENA_EXTRA");
  static_assert(arenaExtrasKey(ARENA_EXTRA, sizeof(ARENA_EXTRA) / sizeof(uint32_t), false) ==
                    swat_arena_extras_key, "ARENA_EXTRA changed: rerun romconv");

protected:
  uint8_t dswA() override { return SWAT_SWA; }
  uint8_t dswB() override { return SWAT_SWB; }
};

#endif
