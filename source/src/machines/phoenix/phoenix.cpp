#include "../../catalog.h"
#ifdef GAME_PHOENIX

// ============================================================================
// galagino - machines/phoenix/phoenix.cpp
//
// Phoenix (Amstar/Centuri 1980, set "phoenix" base MAME).
// CPU Z80 + 2-layer tilemap (FG+BG con scroll BG) + palette PROM 256 colori.
// NESSUN IRQ vblank: il game polla bit 7 di 0x7800 (DSW0) per sincronizzazione.
// Audio TMS3617 custom approssimato in PhoenixSound (phoenix_sound.cpp).
//
// Monitor VERTICALE (ROT90). Arcade landscape MAME 256x208 (32 col x 26 row);
// reso qui in portrait 208x256 dentro il framebuffer galagino 224x288, con la
// rotazione 90 gradi cablata nella matematica dei tile (come galaxian).
// ============================================================================
#include "phoenix.h"
#include "phoenix_rom.h"
#include "phoenix_bgtiles.h"
#include "phoenix_fgtiles.h"
#include "phoenix_palette.h"

phoenix::phoenix()
  : phoenix_bgtiles(phoenix_bgtiles_blob),
    phoenix_fgtiles(phoenix_fgtiles_blob),
    phoenix_rom(phoenix_rom_blob) {
  bg_tiles = phoenix_bgtiles.data();
  fg_tiles = phoenix_fgtiles.data();
}

#define FB_W        224     // larghezza framebuffer galagino
#define PX_OFFSET   8       // (224-208)/2, centratura orizzontale portrait
#define ARCADE_COLS 26      // tile per riga portrait (208 px)
#define FIRST_ROW   2       // strip of portrait Y 0
#define LAST_ROW    33

void phoenix::init(Input *in, unsigned short *fb,
                   sprite_S *sb, unsigned char *mem) {
  machineBase::init(in, fb, sb, mem);
  vram = (vram_t*)memory;
}

void phoenix::reset() {
  machineBase::reset();

  scroll_x = 0;
  video_page = 0;
  palette_bank = 0;
  vblank_active = false;
  mapVram();
}

const Logo &phoenix::logo(void) {
  return phoenix_logo;
}

// 16 KB ROM and the current video RAM page (mapVram()); I/O is left for
// ioRead / ioWrite
void phoenix::start(void) {
  map.mapRead(0x0000, 0x3fff, phoenix_rom.data());
  mapVram();
  selectCpu(0, map);
}

// The video RAM page the video register selects, at 0x4000. Its first
// write marks the boot, so writes are mapped once the game has started.
void phoenix::mapVram() {
  unsigned char *page = (*vram)[video_page];
  map.unmap(0x4000, 0x4fff);
  map.mapRead(0x4000, 0x4fff, page);
  if (game_started) {
    map.mapWrite(0x4000, 0x4fff, page);
  }
}

unsigned char phoenix::ioRead(unsigned short Addr) {
  // I/O area: 0x5000-0x6FFF write-only (read open bus)
  if (Addr >= 0x5000 && Addr <= 0x6FFF) return 0xFF;

  // IN0 read 0x7000-0x77FF — ACTIVE LOW (idle=1, pressed=0), verificato su
  // MAME phoenix_v.cpp player_input_r(). Mapping bit determinato su cabinet:
  // bit0 COIN, bit1 START, bit4 FIRE, bit5 RIGHT, bit6 LEFT, bit7 BARRIER.
  if (Addr >= 0x7000 && Addr <= 0x77FF) {
    unsigned int  b = input->buttons_get();
    unsigned char v = 0xff;     // idle = all 1s (ACTIVE LOW)
    if (b & BUTTON_COIN)  v &= ~0x01;   // bit 0 COIN1
    if (b & BUTTON_START) v &= ~0x02;   // bit 1 START1
    if (b & BUTTON_LEFT)  v &= ~0x40;   // bit 6 = LEFT (MAME)
    if (b & BUTTON_RIGHT) v &= ~0x20;   // bit 5 = RIGHT (MAME)
    #ifdef GALAGINO_CONTROLLER
    if (b & BUTTON_A)     v &= ~0x10;   // bit 4 = FIRE
    if (b & BUTTON_X)     v &= ~0x10;   // bit 4 = FIRE
    if (b & BUTTON_B)     v &= ~0x80;   // bit 7 = SHIELD/BARRIER
    if (b & BUTTON_Y)     v &= ~0x80;   // bit 7 = SHIELD/BARRIER
    #else
    if (b & BUTTON_FIRE)  v &= ~0x10;   // bit 4 = FIRE
    if (b & BUTTON_UP)    v &= ~0x80;   // bit 7 = SHIELD/BARRIER
    if (b & BUTTON_DOWN)  v &= ~0x80;   // bit 7 = SHIELD/BARRIER
    if (b & BUTTON_B)     v &= ~0x80;   // bit 7 = SHIELD/BARRIER (BT pad)
    #endif
    return v;
  }

  if (Addr >= 0x7800 && Addr <= 0x7fff) {
    unsigned char vblank_bit = vblank_active ? 0x00 : 0x80;
    return (PHOENIX_DSW0 & 0x7f) | vblank_bit;
  }

  return 0xff;
}

// ── Z80 memory write ──
void phoenix::ioWrite(unsigned short Addr, unsigned char Value) {
  if (Addr < 0x4000) return; // ROM: ignore

  // VRAM 0x4000-0x4FFF (page corrente): the first write, then mapped
  if (Addr <= 0x4FFF) {
    (*vram)[video_page][Addr & 0x0FFF] = Value;
    game_started = 1;
    mapVram();
    return;
  }

  // videoreg_w 0x5000-0x57FF (bit0 page sel, bit1 palette bank)
  if (Addr >= 0x5000 && Addr <= 0x57FF) {
    video_page = Value & 0x01;
    palette_bank = (Value >> 1) & 0x01;
    mapVram();
    return;
  }

  // scroll_w 0x5800-0x5FFF
  if (Addr >= 0x5800 && Addr <= 0x5FFF) {
    scroll_x = Value;
    return;
  }

  // sound control A 0x6000-0x67FF (effect 2: shoot tone / wing)
  if (Addr >= 0x6000 && Addr <= 0x67FF) {
    soundregs[0] = Value;
    return;
  }

  // sound control B 0x6800-0x6FFF (effect 1: noise/explosion + melody)
  if (Addr >= 0x6800 && Addr <= 0x6FFF) {
    soundregs[1] = Value;
    return;
  }
}

// ── Frame loop ──
// Phoenix MASTER_CLOCK = 11 MHz, CPU_CLOCK = 5.5 MHz. 60 fps ≈ 92K cicli Z80.
// VBLANK pilotato in 2 fasi DENTRO run_frame:
//   - fase display: vblank_active=false (bit 7 = 1), 84% dei loop (~14 ms)
//   - fase vblank:  vblank_active=true  (bit 7 = 0), 16% dei loop (~2.6 ms)
// Garantisce 1 transizione 1→0 per ogni run_frame, visibile al polling Z80.
// Soluzione molto piu' affidabile della precedente basata su micros() che
// soffriva di timing race con il main loop.
#define PHOENIX_LOOPS_PER_FRAME  2500
#define PHOENIX_DISPLAY_PHASE    2100   // 84% di 2500

void phoenix::run_frame() {
  vblank_active = false;
  for (int i = 0; i < PHOENIX_LOOPS_PER_FRAME; i++) {
    if (i == PHOENIX_DISPLAY_PHASE)
      vblank_active = true;
    StepZ80(cpu); StepZ80(cpu); StepZ80(cpu); StepZ80(cpu);
  }
}

void phoenix::prepare_frame() {}

// ============================================================================
// Render (ROT90): portrait Y = arcade X, panel line 16 + Y; arcade tile row
// ty -> panel column PX_OFFSET + 8 * (25 - ty).
//   1. BG layer, opaque, scrolled (m_bg_tilemap->set_scrollx): arcade tile
//      column tx at portrait Y (8 * tx - scroll_x) & 0xff, wrapping at 256.
//   2. FG layer on top, no scroll, pen 0 transparent.
//
// MAME convention:
//   FG tile = vram[idx][tile_index]         + GFX fgtiles (gfx_set 1)
//   BG tile = vram[idx][tile_index + 0x800] + GFX bgtiles (gfx_set 0)
// ============================================================================

// One arcade tile column (codes = its tile of row 0, rows 32 bytes apart)
// at panel line y, color bank | palette bank in bank
void phoenix::draw_layer(const blit::Strip &strip, const unsigned char *codes,
                         const unsigned short (*tiles)[8], int y, unsigned char bank,
                         uint16_t opaque) {
  for (int pcol = 0; pcol < ARCADE_COLS; pcol++) {
    const unsigned char code = codes[(25 - pcol) << 5];
    const unsigned short *pal = &phoenix_palette[(((code >> 5) & 0x07) | bank) << 2];
    const blit::Cells<uint16_t> tile = {tiles[code], 8, 8};
    blit::draw(strip, tile, PX_OFFSET + (pcol << 3), y, FLIP_NONE, pal, opaque);
  }
}

void phoenix::render_row(short row) {
  if (row < FIRST_ROW || row > LAST_ROW) {
    return;
  }

  const unsigned char *vp = (*vram)[video_page];
  const blit::Strip strip(frame_buffer, FB_W, 8 * row);
  const int prow = row - FIRST_ROW;          // arcade tile column of the FG
  const unsigned char bank = palette_bank << 4;

  // BG: the strip shows one tile column, or two when scroll_x is not a
  // multiple of 8
  const int fx = ((prow << 3) + scroll_x) & 0xFF;  // arcade X of strip line 0
  const int columns = (fx & 7) ? 2 : 1;
  for (int k = 0; k < columns; k++) {
    const int tx = ((fx >> 3) + k) & 31;
    draw_layer(strip, vp + 0x800 + tx, bg_tiles, strip.top - (fx & 7) + (k << 3), bank, blit::ALL);
  }

  draw_layer(strip, vp + prow, fg_tiles, strip.top, bank | 0x08, blit::SKIP_PEN0);
}


#endif // GAME_PHOENIX
