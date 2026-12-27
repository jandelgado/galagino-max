#ifndef TRACKFLD_H
#define TRACKFLD_H

#include "trackfld_board.h"
#include "trackfld_dipswitches.h"
#include "trackfld_logo.h"

// Track & Field (Konami 1983), MAME konami/trackfld.cpp: memory maps, I/O
// and sprite RAM format. The rest is trackfldBoard.

// memory[] offsets
#define TF_MEM_RAM   0x0000  // main 1800-1fff
#define TF_MEM_SPR2  0x0000  //   1800-183f sprite attr / y
#define TF_MEM_SCRL  0x0040  //   1840-185f row scroll low byte
#define TF_MEM_SPR   0x0400  //   1c00-1c3f sprite x / code
#define TF_MEM_SCRH  0x0440  //   1c40-1c5f row scroll bit 8
#define TF_MEM_NVRAM 0x0800  // main 2800-2fff (world records, not persisted)
#define TF_MEM_VRAM  0x1000  // main 3000-37ff
#define TF_MEM_CRAM  0x1800  // main 3800-3fff
#define TF_MEM_SND   0x2000  // Z80 4000-43ff
#define TF_MEM_END   0x2400
static_assert(TF_MEM_END <= RAMSIZE, "trackfld RAM does not fit");

class trackfld : public trackfldBoard {
protected:
  Asset<unsigned char, COMPRESSED> trackfld_rom_main;
  Asset<unsigned char, COMPRESSED> trackfld_rom_sound;
  Asset<unsigned char, COMPRESSED> trackfld_vlm;
  Asset<uint32_t[8], COMPRESSED> trackfld_tilemap;
  Asset<uint32_t[32], COMPRESSED> trackfld_spritemap;

public:
  trackfld();

  uint8_t machineType() override { return MCH_TRACKFLD; }
  unsigned char m6809_read(m6809_state *s, uint16_t addr) override;
  void m6809_write(m6809_state *s, uint16_t addr, uint8_t val) override;

  void start() override;
  static const Logo &logo(void) { return trackfld_logo; }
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
  static const int SPRITE_BYTES = 0x40; // 32 sprites x 2 bytes per bank

  Z80Map map;  // sound Z80
};

#endif
