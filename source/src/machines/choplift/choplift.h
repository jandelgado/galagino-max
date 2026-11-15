#ifndef CHOPLIFT_H
#define CHOPLIFT_H

#include "../system1/system1.h"
#include "choplift_arena_plan.h"
#include "choplift_dipswitches.h"

// Choplifter (Sega 1985), unprotected set chopliftu on the System 2 board
class choplift : public system1 {
public:
  choplift();

  void reset() override;
  uint8_t machineType() override { return MCH_CHOPLIFT; }
  static const Logo &logo(void);

#ifdef LED_PIN
  static const CRGB MENU_LEDS[NUM_LEDS];
  void gameLeds(CRGB *leds) override;
#endif

  // system1's Z80 maps
  static constexpr uint32_t ARENA_EXTRA[] = { 1536 };
  static_assert(ARENA_EXTRA[0] == MAPS_BYTES, "update ARENA_EXTRA");
  static_assert(arenaExtrasKey(ARENA_EXTRA, sizeof(ARENA_EXTRA) / sizeof(uint32_t), false) ==
                    choplift_arena_extras_key, "ARENA_EXTRA changed: rerun romconv");

protected:
  uint8_t dswA() override { return CHOPLIFT_OPTIONS; }
  uint8_t dswB() override { return CHOPLIFT_COINAGE; }
};

#endif
