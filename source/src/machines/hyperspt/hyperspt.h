#ifndef HYPERSPT_H
#define HYPERSPT_H

#include "../trackfld/trackfld_board.h"
#include "hyperspt_arena_plan.h"
#include "hyperspt_dipswitches.h"
#include "hyperspt_logo.h"

// Hyper Sports (Konami 1984), MAME konami/hyperspt.cpp: memory maps, I/O and
// sprite RAM format, the same main board as Road Fighter. The rest is
// trackfldBoard.

// memory[]: main CPU address for 1000-3fff, sound RAM below it
#define HS_MEM_SND    0x0000  // Z80 4000-4fff
#define HS_MEM_SPR    0x1000  // 1000-10bf sprites, 48 x 4
#define HS_MEM_SCROLL 0x10c0  // 10c0-10ff scroll per tile row, low and high byte
#define HS_MEM_VRAM   0x2000  // 2000-27ff
#define HS_MEM_CRAM   0x2800  // 2800-2fff
#define HS_MEM_END    0x4000  // 3000 RAM, 3800 NVRAM (world records, not persisted)
static_assert(HS_MEM_END <= RAMSIZE, "hyperspt RAM does not fit");

class hyperspt : public trackfldBoard {
protected:
  hyperspt_rom_main_asset hyperspt_rom_main;
  hyperspt_rom_sound_asset hyperspt_rom_sound;
  hyperspt_vlm_asset hyperspt_vlm;
  hyperspt_tilemap_asset hyperspt_tilemap;
  hyperspt_spritemap_asset hyperspt_spritemap;

public:
  hyperspt();

  // the board's 6809 map (size on 32 bit targets; the host Arena is not planned)
  static constexpr uint32_t ARENA_EXTRA[] = { 768 };
  static_assert(sizeof(void *) != 4 || sizeof(MemMap) == ARENA_EXTRA[0], "update ARENA_EXTRA");
  static_assert(arenaExtrasKey(ARENA_EXTRA, sizeof(ARENA_EXTRA) / sizeof(uint32_t), false) ==
                    hyperspt_arena_extras_key, "ARENA_EXTRA changed: rerun romconv");

  uint8_t machineType() override { return MCH_HYPERSPT; }
  unsigned char m6809_read(m6809_state *s, uint16_t addr) override;
  void m6809_write(m6809_state *s, uint16_t addr, uint8_t val) override;

  void reset() override;
  void start() override;
  static const Logo &logo(void) { return hyperspt_logo; }
#ifdef LED_PIN
  static const CRGB MENU_LEDS[NUM_LEDS];
  void gameLeds(CRGB *leds) override;
#endif

protected:
  // sound Z80
  unsigned char ioRead(unsigned short Addr) override;
  void ioWrite(unsigned short Addr, unsigned char Value) override;

  void map_main() override;
  void latch_rows(VideoState &s) override;
  void add_sprites() override;
  void run_sound_line() override;

private:
  bool sound_idle() const;

  int32_t sound_debt = 0;  // sound Z80 cycles to run, in 1/256
  Z80Map map;              // sound Z80
};

#endif
