#ifndef PHOENIX_H
#define PHOENIX_H

#include "../mappedZ80.h"
#include "../../emulation/blit.h"
#include "phoenix_sound.h"
#include "phoenix_logo.h"
#include "phoenix_dipswitches.h"

// ============================================================================
// Phoenix (Amstar/Centuri 1980) — driver MAME phoenix/phoenix.cpp
// CPU Z80, schermo 208x208 portrait (cabinet ROT270), 2 layer tilemap
// (FG + BG), 256 colori palette PROM, no IRQ (game polla VBLANK su DSW0 bit 7),
// audio TMS3617 custom NON emulato (silenzio).
//
// Memory map Z80:
//   0x0000-0x3FFF  ROM (16 KB)
//   0x4000-0x4FFF  VRAM 4 KB con 2 PAGINE (page index = videoreg bit 0)
//                    FG tilemap = vram[idx][0x000..0x3FF]
//                    BG tilemap = vram[idx][0x800..0xBFF]
//   0x5000-0x57FF  videoreg_w  (bit 0=page sel, bit 1=palette bank, cocktail)
//   0x5800-0x5FFF  scroll_w    (BG horizontal scroll, 8-bit)
//   0x6000-0x67FF  sound A control (soundregs[0]: FIRE/WING/SWOOP + boom ship)
//   0x6800-0x6FFF  sound B control (soundregs[1]: HIT enemies + melody select)
//   0x7000-0x77FF  IN0 read
//   0x7800-0x7FFF  DSW0 read (bit 7 = VBLANK live)
//
// Tiles: 8x8, 2bpp, 256 per layer, romconv cells in panel orientation.
//
// Color attribute (MAME phoenix_v.cpp):
//   col_raw = (code >> 5) & 0x07
//   col = ((col_raw & 0x01) << 2) | (col_raw & 0x06) | ((col_raw & 0x06) >> 1)
//   final_col = col | (palette_bank ? 8 : 0)            // 4-bit, 0..15
//   pen index in palette[256] = final_col * 4 + raw_pen
// ============================================================================

class phoenix : public mappedZ80 {
protected:
  // ROM assets, unpacked into the Arena on first data()
  Asset<unsigned short[8], COMPRESSED> phoenix_bgtiles;
  Asset<unsigned short[8], COMPRESSED> phoenix_fgtiles;
  Asset<unsigned char, COMPRESSED> phoenix_rom;
public:
  phoenix();

  void init(Input *input, unsigned short *framebuffer,
            sprite_S *spritebuffer, unsigned char *memorybuffer) override;
  void reset() override;
  void start(void) override;

  uint8_t machineType()      override { return MCH_PHOENIX; }
  // silent until the game starts
  void renderAudio(int16_t *out, int n) override {
    if (!game_started) {
      memset(out, 0, n * sizeof(*out));
      return;
    }
    sound.render(soundregs, out, n);
  }

  void run_frame()           override;
  void prepare_frame()       override;
  void render_row(short row) override;

  static const Logo &logo(void);

protected:
  unsigned char ioRead(unsigned short Addr) override;
  void ioWrite(unsigned short Addr, unsigned char Value) override;
  unsigned char ioFetch(unsigned short Addr) override { return 0x00; }  // no opcode outside the ROM: NOP

private:
  void draw_layer(const blit::Strip &strip, const unsigned char *codes,
                  const unsigned short (*tiles)[8], int y, unsigned char bank, uint16_t opaque);
  void mapVram();

  typedef unsigned char vram_t[2][0x1000];
  vram_t* vram = nullptr;
  static_assert(sizeof(vram_t) <= RAMSIZE, "RAMSIZE is too low");

  unsigned char scroll_x;        // BG horizontal scroll
  unsigned char video_page;      // bit 0 from videoreg - page select
  unsigned char palette_bank;    // bit 1 from videoreg - palette bank

  // VBLANK polling (no IRQ): pilotato deterministicamente in 2 fasi dentro
  // run_frame (vblank_active=true → bit 7 = 0; false → bit 7 = 1).
  bool vblank_active = false;
  Z80Map map;

  // Cached: render reads these per tile.
  const unsigned short (*bg_tiles)[8] = nullptr;
  const unsigned short (*fg_tiles)[8] = nullptr;

private:
  PhoenixSound sound;
};

#endif
