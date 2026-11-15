#ifndef GARDIA_H
#define GARDIA_H

#include "../system1/system1.h"
#include "gardia_arena_plan.h"
#include "gardia_dipswitches.h"

// Gardia (Coreland / Sega 1986), 317-0006 encrypted main CPU, banked main ROM
class gardia : public system1 {
public:
  gardia();

  uint8_t machineType() override { return MCH_GARDIA; }
  static const Logo &logo(void);

#ifdef LED_PIN
  static const CRGB MENU_LEDS[NUM_LEDS];
  void gameLeds(CRGB *leds) override;
#endif

  // system1's Z80 maps
  static constexpr uint32_t ARENA_EXTRA[] = { 1536 };
  static_assert(ARENA_EXTRA[0] == MAPS_BYTES, "update ARENA_EXTRA");
  static_assert(arenaExtrasKey(ARENA_EXTRA, sizeof(ARENA_EXTRA) / sizeof(uint32_t), false) ==
                    gardia_arena_extras_key, "ARENA_EXTRA changed: rerun romconv");

protected:
  uint8_t dswA() override { return GARDIA_SWA; }
  uint8_t dswB() override { return GARDIA_SWB; }
};

#endif
