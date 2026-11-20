#ifndef POLEPOS_H
#define POLEPOS_H

#include "polepos_arena_plan.h"
#include "polepos_board.h"
#include "polepos_logo.h"

// Pole Position (Namco 1982), MAME set polepos (World). Board in
// poleposBoard; this class owns the ROM assets.
class polepos : public poleposBoard {
private:
  polepos_rom_z80_asset polepos_rom_z80;
  polepos_rom_sub1_asset polepos_rom_sub1;
  polepos_rom_sub2_asset polepos_rom_sub2;
  polepos_alpha_tiles_asset polepos_alpha_tiles;
  polepos_bg_tiles_asset polepos_bg_tiles;
  polepos_sprites16_asset polepos_sprites16;
  polepos_sprites32_asset polepos_sprites32;
  polepos_road_asset polepos_road;
  polepos_scale_asset polepos_scale;
  polepos_alpha_colors_asset polepos_alpha_colors;
  polepos_bg_colors_asset polepos_bg_colors;
  polepos_sprite_colors_asset polepos_sprite_colors;
  polepos_road_colors_asset polepos_road_colors;
  polepos_opaque_asset polepos_opaque;
  polepos_vpos_asset polepos_vpos;
  polepos_engine_asset polepos_engine;
  polepos_voice_asset polepos_voice;

public:
  polepos();
  uint8_t machineType() override { return MCH_POLEPOS; }
  static const Logo &logo(void) { return polepos_logo; }
#ifdef LED_PIN
  static const CRGB MENU_LEDS[NUM_LEDS];
  void gameLeds(CRGB *leds) override;
#endif

private:
  // Arena allocations besides the assets, in order: romconv plans the assets
  // around them (literals: romconv parses this line). The 54xx program
  // (member init), Render (ctor), Z8002 tables and Pages (start), sizes on
  // 32 bit targets (the host Arena is not planned).
  static constexpr uint32_t ARENA_EXTRA[] = { 1024, 4168, 18240, 3072 };
  static_assert(sizeof(void *) != 4 || (sizeof(Render) == ARENA_EXTRA[1] && sizeof(Z8002::Tables) == ARENA_EXTRA[2] &&
                                        sizeof(Pages) == ARENA_EXTRA[3]), "update ARENA_EXTRA");
  static_assert(arenaExtrasKey(ARENA_EXTRA, sizeof(ARENA_EXTRA) / sizeof(uint32_t), false) ==
                polepos_arena_extras_key, "ARENA_EXTRA changed: rerun romconv");
};

#endif
