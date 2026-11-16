#ifndef TODRUAGA_H
#define TODRUAGA_H

// ============================================================================
// The Tower of Druaga (Namco 1984) — STESSO hardware di Mappy ("Super Pacman
// class", driver MAME mappy.cpp, config todruaga = digdug2 + gfx_todruaga):
// 2x MC6809E @ 1.536MHz (main + sound), WSG 15XX 8 voci a 24kHz nativi,
// tilemap 36x60 con scroll + 2x2 colonne fisse, 64 sprite 16x16 4bpp.
//
// Differenze rispetto a mappy (vedi src/machines/mappy/mappy.h per tutto
// il resto, incluse le note sulle prestazioni rom_direct/DRAM):
//  - ROM main 32KB @0x8000-0xFFFF (mappy: 24KB @0xA000)
//  - namcoio#1 (0x4810) e' un 56XX, non un 58XX: dipmux al mode 9 (non 4)
//    e bootcheck a CHECKSUM al mode 8 (niente LFSR); il 58XX resta su
//    namcoio#0 per crediti/input
//  - sprite con 64 gruppi colore (lookup PROM td1-7.5k da 0x400 byte)
//  - joystick 4 direzioni + bottone (mappy: solo destra/sinistra)
// ============================================================================

#include "../machineBase.h"
#include "../../emulation/namco_wsg.h"
#include "../../emulation/mem_map.h"
#include "../../emulation/blit.h"
#include "../namcoio.h"
#include "../../cpus/m6809/m6809.h"
#include "todruaga_rom_main.h"
#include "todruaga_rom_sub.h"
#include "todruaga_tilemap.h"
#include "todruaga_spritemap.h"
#include "todruaga_cmap.h"
#include "todruaga_wavetable.h"
#include "todruaga_dipswitches.h"
#include "todruaga_logo.h"

// Interleave CPU identico a mappy (vedi commento in mappy.h: NON alzare
// senza controllare DEBUG_TIMING, run_frame oltre i 16.6ms = frame persi)
#define TODRUAGA_SLICES 1600

// Layout del buffer memory[] condiviso (RAMSIZE 16KB), indirizzi CPU main
// IDENTICI agli offset fino a 0x27FF (come mappy):
//   0x0000-0x0FFF  VRAM (tile 0x000-0x7FF, attributi 0x800-0xFFF)
//   0x1000-0x27FF  work RAM main con sprite RAM annegata
//     (tab1 tile/colore @0x1780, tab2 Y/X @0x1F80, tab3 flags @0x2780)
//   0x2800-0x2BFF  RAM condivisa main 0x4000-0x43FF / sub 0x0000-0x03FF
//     (i primi 0x40 byte sono i registri WSG 15XX read by renderAudio)
#define TODRUAGA_SHARED_OFF 0x2800

class todruaga : public machineBase
{
protected:
  // ROM assets, unpacked into the Arena on first data()
  Asset<unsigned short[16], COMPRESSED> todruaga_colormap_sprites;
  Asset<unsigned char, COMPRESSED> todruaga_rom_main;
  Asset<unsigned char, COMPRESSED> todruaga_rom_sub;
  Asset<uint32_t[32], COMPRESSED> todruaga_sprites;
  Asset<unsigned short[8], COMPRESSED> todruaga_tilemap;
public:
    todruaga();

    uint8_t machineType() override { return MCH_TODRUAGA; }
    signed char useVideoHalfRate() override { return 1; }

    void reset() override;

    unsigned char m6809_read(m6809_state *s, uint16_t addr) override;
    void m6809_write(m6809_state *s, uint16_t addr, uint8_t val) override;
    unsigned char m6809_read_opcode(m6809_state *s, uint16_t addr) override;

    void run_frame(void) override;
    void prepare_frame(void) override;
    void render_row(short row) override;

    // audio WSG 15XX 8 voices, registers at the start of the shared RAM
    void renderAudio(int16_t *out, int n) override {
      wsg.render(memory + TODRUAGA_SHARED_OFF, todruaga_wavetable, wsg_enable != 0, out, n);
      audioShiftRight(out, n, 1);
    }

    static const Logo &logo(void) { return todruaga_logo; }

protected:
    void blit_tile(const blit::Strip &strip, unsigned short idx, short x, char prio);
    void blit_sprite(const blit::Strip &strip, unsigned char s);

private:
    void render_tiles(const blit::Strip &strip, short row, char prio);
    void mainlatch_w(uint16_t addr);
    void map_cpus(void);
    bool poll_idle(m6809_state &cpu, uint16_t loop, uint8_t lda_len, uint16_t flag);

    // --- Namco custom I/O: chip 0 = 58XX (crediti/input), chip 1 = 56XX
    // (DIP switch); protocolli da MAME namcoio.cpp ---
    void io_chips_reset(void);
    unsigned char io_in(unsigned char chip, unsigned char port);

    m6809_state main_cpu;
    m6809_state sub_cpu;

    // ROM + grafica copiate in DRAM interna al reset (lazy, stile mappy:
    // vedi commento dettagliato in mappy.h). Totale ~47KB: ROM main 32KB +
    // ROM sub 8KB + tilemap 4KB + colormap 3KB (le sprite hanno 64 gruppi).
    // Se l'alloc fallisce i puntatori restano sulla flash (lento ma vivo).
    const unsigned char *rom_main;               // 32KB, main 0x8000-0xFFFF
    const unsigned char *rom_sub;                // 8KB, sub 0xE000-0xFFFF
    const unsigned short (*tiles)[8];            // 4KB, todruaga_tilemap
    const unsigned short (*cmap_tiles)[4];       // 512B
    const unsigned short (*cmap_prio)[4];        // 512B
    const unsigned short (*cmap_sprites)[16];    // 2KB (64 gruppi x 16)

    // RAM and ROM pages of each CPU, in the Arena after the assets
    struct CpuMaps {
      MemMap main, sub;
    };
    CpuMaps *maps;

    NamcoIO io[2];
    unsigned char dipmux_sel;      // LS157: 0 = DSW2 nibble basso, 1 = alto

    // mainlatch LS259 @0x5000 main / 0x2000 sub (A0 = dato), come mappy:
    // Q0 = sub irq mask, Q1 = main irq mask, Q2 = flip (ignorato),
    // Q3 = sound enable, Q4 = !reset namcoio, Q5 = !reset sub CPU
    unsigned char main_irq_mask, sub_irq_mask;
    unsigned char wsg_enable;
    unsigned char sub_reset, io_reset;

    unsigned char scroll;          // 0x3800-0x3FFF: m_scroll = offset >> 3

private:
  Namco15xx wsg;
};

#endif
