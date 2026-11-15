#ifndef DKONG3_H
#define DKONG3_H

#include "dkong3_logo.h"
#include "../../cpus/m6502/m6502.h"
#include "../../emulation/mem_map.h"
#include "../tileaddr.h"
#include "../mappedZ80.h"

#define DK3_DSW1 0x00
#define DK3_DSW2 0x00

// Minimal NES APU state — no dynamic allocation, ~90 bytes per instance
struct dk3_apu_t {
    // Pulse channels (2)
    uint8_t  p_ctrl[2];     // $4000/$4004: DDlcVVVV
    uint16_t p_timer[2];    // 11-bit period
    bool     p_en[2];       // enabled ($4015 bits 0-1)
    int      p_cnt[2];      // synthesis countdown
    uint8_t  p_seq[2];      // duty sequencer 0-7
    uint8_t  p_env_vol[2];  // current envelope volume (0-15)
    uint8_t  p_env_cnt[2];  // envelope divider counter
    bool     p_env_rst[2];  // restart flag — set on $4003/$4007 write
    uint8_t  p_len[2];      // length counter (decrements at 120 Hz)
    uint8_t  p_sweep[2];    // $4001/$4005: EPPPNSSS
    uint8_t  p_sweep_cnt[2];// sweep divider counter
    bool     p_sweep_rst[2];// sweep reload flag — set on $4001/$4005 write

    // Triangle
    uint16_t t_timer;
    bool     t_en;
    int      t_cnt;
    uint8_t  t_seq;         // 0-31
    uint8_t  t_lin_ctrl;    // $4008: bit7=halt/loop, bits0-6=linear counter reload
    uint8_t  t_lin;         // linear counter current value (decrements at 240 Hz)
    bool     t_lin_reload;  // reload flag — set on $400B write
    uint8_t  t_len;         // length counter (decrements at 120 Hz)

    // Noise
    uint8_t  n_ctrl;        // $400C full byte: DDlcVVVV
    uint8_t  n_period_idx;  // 4-bit index from $400E
    bool     n_mode;        // bit 7 of $400E
    bool     n_en;          // $4015 bit 3
    int      n_cnt;
    uint16_t n_lfsr;        // 15-bit LFSR
    uint8_t  n_env_vol;     // current envelope volume
    uint8_t  n_env_cnt;     // envelope divider counter
    bool     n_env_rst;     // restart flag — set on $400F write
    uint8_t  n_len;         // length counter (decrements at 120 Hz)
};

class dkong3 : public mappedZ80
{
protected:
  // ROM assets, unpacked into the Arena on first data()
  Asset<unsigned char, COMPRESSED> dkong3_rom_cpu;
  Asset<unsigned char, COMPRESSED> dkong3_rom_sound_a;
  Asset<unsigned char, COMPRESSED> dkong3_rom_sound_b;
  Asset<uint32_t[16], COMPRESSED> dkong3_sprites;
  Asset<unsigned short[8], COMPRESSED> dkong3_tilemap;
public:
    dkong3();

    void reset() override;
    void start() override;
    void renderAudio(int16_t *out, int n) override;

    uint8_t machineType() override { return MCH_DKONG3; }

    void prepare_frame(void) override;
    void run_frame(void) override;
    void render_row(short row) override;
    static const Logo &logo(void);

    // APU sample ring: run_frame() writes, renderAudio() reads
    static const int DK3_SAMPLES = 1024;
    uint16_t dk3_rptr = 0;
    uint16_t dk3_wptr = 0;
    short    dk3_samples[DK3_SAMPLES];

#ifdef LED_PIN
    static const CRGB MENU_LEDS[NUM_LEDS];
    void gameLeds(CRGB *leds) override;
#endif

protected:
    unsigned char ioRead(unsigned short Addr) override;
    void ioWrite(unsigned short Addr, unsigned char Value) override;

    void blit_tile(short row, char col) override;
    void blit_sprite(short row, unsigned char s) override;

private:
    // Video state
    unsigned char palette_bank = 0;
    unsigned char gfx_bank     = 0;
    unsigned char flip_screen  = 0;

    // Memory regions — pointers into machineBase::memory (16 KB)
    // Layout: [0x0000-0x0FFF] general_ram (4 KB)
    //         [0x1000-0x13FF] sprite_ram  (1 KB)
    //         [0x1400-0x17FF] video_ram   (1 KB)
    unsigned char *general_ram;
    unsigned char *sprite_ram;
    unsigned char *video_ram;

    // Cached: hot path reads these per access; data() checks the cache on every call.
    const unsigned char *rom_ptr = nullptr;
    const unsigned char *snd_rom_ptr[2] = { nullptr, nullptr };  // sound CPU #0, #1
    Z80Map map;  // main CPU

    // Sound latches (Z80 writes, RP2A03 reads)
    // latch[0]: $7C00 → CPU A $4016
    // latch[1]: $7C80 → CPU A $4017
    // latch[2]: $7D00 → CPU B $4016
    unsigned char sound_latch[3];

    uint8_t coin_latch = 0;  // counts down reads; bit HIGH only for first N reads after press
    bool    coin_prev  = false; // previous BUTTON_COIN state for rising-edge detection

    // RP2A03 internal RAM (2 KB each)
    static const uint16_t SND_RAM_END = 0x0800;
    unsigned char snd_ram[2][SND_RAM_END];

    // sound ROM, mirrored up to 0xffff
    static const uint32_t SND_ROM_BASE = 0x8000, SND_ROM_SIZE = 0x2000;

    // Sound CPUs and APUs
    m6502_t    snd_cpu[2];
    MemMap     map_snd[2];  // RAM and ROM pages of snd_cpu
    dk3_apu_t  apu[2];

    void mapSound(int c);

    // 6502 memory callbacks
    static uint8_t snd0_read (m6502_t *cpu, uint16_t addr);
    static void    snd0_write(m6502_t *cpu, uint16_t addr, uint8_t val);
    static uint8_t snd1_read (m6502_t *cpu, uint16_t addr);
    static void    snd1_write(m6502_t *cpu, uint16_t addr, uint8_t val);

};

#endif
