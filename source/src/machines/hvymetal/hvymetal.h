#ifndef HVYMETAL_H
#define HVYMETAL_H

#include "../system1/system1.h"
#include "hvymetal_arena_plan.h"
#include "hvymetal_dipswitches.h"

// Heavy Metal (Sega 1985), 315-5135 encrypted main CPU, banked main ROM
class hvymetal : public system1 {
public:
  hvymetal();

  void reset() override;
  uint8_t machineType() override { return MCH_HVYMETAL; }
  static const Logo &logo(void);

#ifdef LED_PIN
  static const CRGB MENU_LEDS[NUM_LEDS];
  void gameLeds(CRGB *leds) override;
#endif

  // system1's Z80 maps
  static constexpr uint32_t ARENA_EXTRA[] = { 1536 };
  static_assert(ARENA_EXTRA[0] == MAPS_BYTES, "update ARENA_EXTRA");
  static_assert(arenaExtrasKey(ARENA_EXTRA, sizeof(ARENA_EXTRA) / sizeof(uint32_t), false) ==
                    hvymetal_arena_extras_key, "ARENA_EXTRA changed: rerun romconv");

protected:
  uint8_t dswA() override { return HVYMETAL_SWA; }
  uint8_t dswB() override { return HVYMETAL_SWB; }
};

#endif
