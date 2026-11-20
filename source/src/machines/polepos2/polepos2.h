#ifndef POLEPOS2_H
#define POLEPOS2_H

#include "polepos2_arena_plan.h"
#include "polepos2_logo.h"
#include "../polepos/polepos_board.h"

// Pole Position II (Namco 1983), MAME set polepos2 (Japan). The Pole
// Position board (poleposBoard) with more ROM (sub2 24 KB, 512 alpha and
// background chars, 128 big sprites, 32 KB of 52xx voice) and the IC25
// multiplier at sub1 4000-5fff. This class owns the ROM assets.
class polepos2 : public poleposBoard {
private:
  polepos2_rom_z80_asset polepos2_rom_z80;
  polepos2_rom_sub1_asset polepos2_rom_sub1;
  polepos2_rom_sub2_asset polepos2_rom_sub2;
  polepos2_alpha_tiles_asset polepos2_alpha_tiles;
  polepos2_bg_tiles_asset polepos2_bg_tiles;
  polepos2_sprites16_asset polepos2_sprites16;
  polepos2_sprites32_asset polepos2_sprites32;
  polepos2_road_asset polepos2_road;
  polepos2_scale_asset polepos2_scale;
  polepos2_alpha_colors_asset polepos2_alpha_colors;
  polepos2_bg_colors_asset polepos2_bg_colors;
  polepos2_sprite_colors_asset polepos2_sprite_colors;
  polepos2_road_colors_asset polepos2_road_colors;
  polepos2_opaque_asset polepos2_opaque;
  polepos2_vpos_asset polepos2_vpos;
  polepos2_engine_asset polepos2_engine;
  polepos2_voice_asset polepos2_voice;

  // the Z8002 run their code from the page tables: their ROMs in RAM (both
  // CPUs run every cycle); the 52xx voice is streamed sparsely: flash
  static constexpr const char *ARENA_RAM[] = { "polepos2_rom_sub1", "polepos2_rom_sub2" };
  static constexpr const char *ARENA_FLASH[] = { "polepos2_voice" };

public:
  polepos2();
  uint8_t machineType() override { return MCH_POLEPOS2; }
  static const Logo &logo(void) { return polepos2_logo; }
#ifdef LED_PIN
  static const CRGB MENU_LEDS[NUM_LEDS];
  void gameLeds(CRGB *leds) override;
#endif

private:
  // Arena allocations besides the assets, in order: romconv plans the assets
  // around them (literals: romconv parses this line). As polepos: the 54xx
  // program (member init), Render (board ctor), Z8002 tables and Pages
  // (start), sizes on 32 bit targets (the host Arena is not planned).
  static constexpr uint32_t ARENA_EXTRA[] = { 1024, 4168, 18240, 3072 };
  static_assert(sizeof(void *) != 4 || (sizeof(Render) == ARENA_EXTRA[1] && sizeof(Z8002::Tables) == ARENA_EXTRA[2] &&
                                        sizeof(Pages) == ARENA_EXTRA[3]), "update ARENA_EXTRA");
  static_assert(arenaExtrasKey(ARENA_EXTRA, sizeof(ARENA_EXTRA) / sizeof(uint32_t), false) ==
                polepos2_arena_extras_key, "ARENA_EXTRA changed: rerun romconv");
};

#endif
