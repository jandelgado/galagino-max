#ifndef PITFALL2_H
#define PITFALL2_H

#include "../system1/system1.h"
#include "pitfall2_arena_plan.h"
#include "pitfall2_dipswitches.h"

// Pitfall II (Sega 1985), unencrypted set pitfall2u
class pitfall2 : public system1 {
public:
  pitfall2();

  uint8_t machineType() override { return MCH_PITFALL2; }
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
                    pitfall2_arena_extras_key, "ARENA_EXTRA changed: rerun romconv");

protected:
  uint8_t dswA() override { return PITFALL2_SWA; }
  uint8_t dswB() override { return PITFALL2_SWB; }
};

#endif
