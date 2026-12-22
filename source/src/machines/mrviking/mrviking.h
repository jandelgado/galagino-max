#ifndef MRVIKING_H
#define MRVIKING_H

#include "../system1/system1.h"
#include "mrviking_arena_plan.h"
#include "mrviking_dipswitches.h"

// Mister Viking (Sega 1984), 315-5041 encrypted main CPU
class mrviking : public system1 {
public:
  mrviking();

  uint8_t machineType() override { return MCH_MRVIKING; }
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
                    mrviking_arena_extras_key, "ARENA_EXTRA changed: rerun romconv");

protected:
  uint8_t dswA() override { return MRVIKING_SWA; }
  uint8_t dswB() override { return MRVIKING_SWB; }
};

#endif
