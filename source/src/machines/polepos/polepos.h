#ifndef POLEPOS_H
#define POLEPOS_H

#include "../mappedZ80.h"
#include "../../cpus/z8002/z8002.h"
#include "../../emulation/namco54.h"
#include "../../emulation/seqlock.h"
#include "../namco54/namco54_program.h"
#include "polepos_arena_plan.h"
#include "polepos_customs.h"
#include "polepos_logo.h"
#include "polepos_sound.h"
#include "polepos_video.h"

// Pole Position (Namco 1982), MAME namco/polepos.cpp. Machine model after
// QUALIFIER (aedile/PELLETINO games/QUALIFIER/core/polepos.c).
//
//   Z80 3.072 MHz: sound, I/O, coordination. IRQ at lines 64 and 192
//     (latch b0), NMI from the 06xx while a custom chip is selected.
//     0000-2fff ROM, 3000-37ff NVRAM (mirror 3800), 4000-57ff low bytes of
//     the shared 16-bit RAM, 8000-83ff sound RAM (83c0- WSG, mirrors to
//     8fff), 9000/9100 06xx, a000 READY / latch, a100 watchdog, a200/a300
//     engine pitch; port 0 ADC (pedals).
//   2x Z8002 3.072 MHz: sub1 race logic, sub2 road and scenery. NVI at
//     line 240 when enabled (6000), reset lines latch b4 / b5.
//     0000-3fff ROM (to 7fff reads 0), 8000-8fff sprites, 9000-97ff road,
//     9800-9fff alpha, a000-afff view, c000 / c100 scroll registers.
//   264 lines of 192 cycles, CPUs interleaved every 4 lines.
// ROT0: native 256x224 (visible lines 16..239).
class polepos : public mappedZ80 {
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
  // memory[] layout. The shared RAM holds native-endian words in the
  // Z8002's address order (8000-afff); the Z80 sees their low bytes.
  static const uint16_t SPRITE_OFS = 0x0000;  // Z8002 8000-8fff
  static const uint16_t ROAD_OFS = 0x1000;    // 9000-97ff
  static const uint16_t ALPHA_OFS = 0x1800;   // 9800-9fff
  static const uint16_t VIEW_OFS = 0x2000;    // a000-afff
  static const uint16_t SHARED_END = 0x3000;
  static const uint16_t NVRAM_OFS = 0x3000;   // Z80 3000-37ff
  static const uint16_t SNDRAM_OFS = 0x3800;  // Z80 8000-83ff, WSG at +0x3c0
  static const uint16_t RAM_END = 0x3c00;
  static_assert(RAM_END <= RAMSIZE, "polepos RAM exceeds memory[]");

  polepos();
  uint8_t machineType() override { return MCH_POLEPOS; }
  const int renderWidth() override { return polepos_video::OUT_WIDTH; }
  const int renderBuffer() override { return polepos_video::OUT_WIDTH * 2 * 8; }
  void reset() override;
  void start() override;
  void run_frame(void) override;
  void prepare_frame(void) override;
  void render_row(short row) override;
  void renderAudio(int16_t *out, int n) override;
  unsigned char inZ80(unsigned short Port) override;
  void outZ80(unsigned short Port, unsigned char Value) override;
  static const Logo &logo(void) { return polepos_logo; }
#ifdef LED_PIN
  static const CRGB MENU_LEDS[NUM_LEDS];
  void gameLeds(CRGB *leds) override;
#endif

protected:
  unsigned char ioRead(unsigned short Addr) override;
  void ioWrite(unsigned short Addr, unsigned char Value) override;

private:
  static const int SUBS = 2;

  // Z8002 page tables (Arena): ROM, zeros and the shared RAM
  struct Pages {
    const uint16_t *read[SUBS][Z8002::PAGES];
    uint16_t *write[Z8002::PAGES];
  };

  // Video state latched at line 240 and its render copy (video core), Arena
  struct Render {
    Seqlock<polepos_video::VideoState> published;
    polepos_video::VideoState video;
    polepos_video::Renderer renderer;
  };

  static void subWrite(void *ctx, uint16_t addr, uint16_t data, uint16_t mask);
  void latchWrite(uint8_t bit, bool on);
  uint8_t ready() const;
  bool z80Idle(const Z80 &z) const;
  void runZ80(int32_t cycles);
  void runSub(uint8_t i, int32_t cycles);
  void mapSubs();
  void publishVideo();

  const uint8_t *z80Rom;
  const uint16_t *subRom[SUBS];
  uint16_t subRomWords[SUBS];

  Z80Map map;
  Z8002 sub[SUBS];
  const Z8002::Tables *tables = nullptr;
  Pages *pages = nullptr;
  Render *render = nullptr;
  PoleposCustoms customs;
  PoleposSound sound;
  Namco54 n54{namco54Program(), NAMCO54_POLEPOS};   // explosion / skid noise, audio core
  PoleposControls controls;   // wheel and gear lever

  uint8_t latch = 0;          // LS259 at a000-a007
  uint16_t hscroll = 0;       // c000: background
  uint16_t roadVscroll = 0;   // c100: road
  uint16_t scanline = 0;
  uint8_t curSub = 0;         // the Z8002 running, for its NVI enable
  bool subIrqMask = false;    // 6000 / 6002 (one mask for both)
  bool z80Irq = false;        // IRQ line, held until latch b0 clears it
  bool eiShadow = false;
  bool adcDone = false;
  uint8_t adcValue = 0;
  int32_t z80Debt = 0;
  int32_t subDebt[SUBS] = {};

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
