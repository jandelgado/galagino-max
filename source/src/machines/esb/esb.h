#ifndef ESB_H
#define ESB_H

#include "../starwars/starwars_board.h"
#include "../../emulation/slapstic101.h"
#include "esb_arena_plan.h"
#include "esb_logo.h"

// The Empire Strikes Back (Atari 1985), MAME esb, atari/starwars.cpp: the
// Star Wars board (starwars_board.h) with banked main ROM.
//
//   0x6000-0x7fff  bank1, entry = outlatch Q4
//   0x8000-0x9fff  slapstic 137412-101, 4 banks of 8 KB
//   0xa000-0xffff  bank2, entry = outlatch Q4
//
// The slapstic switches banks on read sequences inside its window. It
// must see every access to the window pages its state reacts to: those
// stay out of the 6809 map (esb.cpp WATCHED). During an alt sequence it
// also watches accesses outside the window: the map is off then.
class esb : public starwarsBoard {
  // ROM assets: flash or Arena block per layout in esb_arena_plan.h
  esb_bank1_0_asset esb_bank1_0;
  esb_bank1_1_asset esb_bank1_1;
  esb_slap_0_asset esb_slap_0;
  esb_slap_1_asset esb_slap_1;
  esb_slap_2_asset esb_slap_2;
  esb_slap_3_asset esb_slap_3;
  esb_bank2_0_0_asset esb_bank2_0_0;
  esb_bank2_0_1_asset esb_bank2_0_1;
  esb_bank2_0_2_asset esb_bank2_0_2;
  esb_bank2_1_0_asset esb_bank2_1_0;
  esb_bank2_1_1_asset esb_bank2_1_1;
  esb_bank2_1_2_asset esb_bank2_1_2;
  esb_srom_lo_asset esb_srom_lo;
  esb_srom_hi_asset esb_srom_hi;
  esb_vrom_asset esb_vrom;
  esb_mproms_asset esb_mproms;

public:
  esb();
  uint8_t machineType() override { return MCH_ESB; }
  void reset() override;
  static const Logo &logo() { return esb_logo; }
#ifdef LED_PIN
  static const CRGB MENU_LEDS[NUM_LEDS];
  void gameLeds(CRGB *leds) override;
#endif

  unsigned char m6809_read(m6809_state *s, uint16_t addr) override;
  void m6809_write(m6809_state *s, uint16_t addr, uint8_t val) override;
  unsigned char m6809_read_opcode(m6809_state *s, uint16_t addr) override;

protected:
  void map_main_rom(bool bank) override;

private:
  static const uint8_t PAGES2 = 3; // 8 KB pages of bank2

  uint8_t read_main(uint16_t a);
  void follow_slapstic();

  const uint8_t *bank1[2] = {};
  const uint8_t *slap[4] = {};
  const uint8_t *bank2[2][PAGES2] = {};
  Slapstic101<0x8000> slapstic;
  uint8_t window = 0xff;   // mapped window: bank | WINDOW_ACTIVE, 0xff none
  uint8_t followed = 0xff; // Slapstic101::key() the map follows

  // Arena allocations besides the assets, in order (literals: romconv
  // parses this line): board ctor math RAM and CPU maps, start() line
  // buffers (decode, GO list, lines, raster next / active, strip heads)
  static constexpr uint32_t ARENA_EXTRA[] = { 4096, 1536, 32768, 16400, 32768, 4096, 4096, 120 };
  static_assert(ARENA_EXTRA[0] == StarWarsMath::RAM_SIZE &&
                ARENA_EXTRA[2] == MAX_LINES * sizeof(vec2d::Line) &&
                ARENA_EXTRA[3] >= GO_LIST_BYTES &&
                ARENA_EXTRA[4] == MAX_LINES * sizeof(vec2d::Line) &&
                ARENA_EXTRA[5] == MAX_LINES * sizeof(uint16_t) &&
                ARENA_EXTRA[7] >= STRIP_HEADS_MAX * sizeof(uint16_t), "update ARENA_EXTRA");
  static_assert(sizeof(void *) != 4 || ARENA_EXTRA[1] == MAPS_BYTES, "update ARENA_EXTRA");
  static_assert(arenaExtrasKey(ARENA_EXTRA, sizeof(ARENA_EXTRA) / sizeof(uint32_t), false) ==
                esb_arena_extras_key, "ARENA_EXTRA changed: rerun romconv");
};

#endif
