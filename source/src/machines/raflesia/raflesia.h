#ifndef RAFLESIA_H
#define RAFLESIA_H

#include "../system1/system1.h"
#include "raflesia_arena_plan.h"
#include "raflesia_dipswitches.h"

// Rafflesia (Coreland / Sega 1986), unencrypted set raflesiau
class raflesia : public system1 {
public:
  raflesia();

  uint8_t machineType() override { return MCH_RAFLESIA; }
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
                    raflesia_arena_extras_key, "ARENA_EXTRA changed: rerun romconv");

protected:
  uint8_t dswA() override { return RAFLESIA_SWA; }
  uint8_t dswB() override { return RAFLESIA_SWB; }
};

#endif
