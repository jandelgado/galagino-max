#ifndef TUTANKHM_H
#define TUTANKHM_H

#include "../mappedZ80.h"
#include "../konami/konami_sound.h"
#include "../../emulation/seqlock.h"
#include "tutankhm_dipswitches.h"
#include "tutankhm_logo.h"

// Tutankham (Konami/Stern 1982)
//   Main CPU: MC6809E @ 1.5 MHz
//   Sound: timeplt_audio (Z80 @ 1.789 MHz + 2x AY-3-8910)
//   Video: 256x256 bitmap, 4bpp, ROT90
//
// Memory layout in shared memory[] buffer:
//   0x0000-0x07FF: Work RAM (2KB, maps to CPU 0x8800-0x8FFF)
//   0x0800-0x080F: Palette RAM (16 bytes, maps to CPU 0x8000-0x800F)
//   Total: 0x0810 = 2064 bytes (fits in RAMSIZE 9344)
//
// Video RAM (32KB) is allocated separately in PSRAM.

#define TUT_WORKRAM   0x0000
#define TUT_PALETTE   0x0800

class tutankhm : public mappedZ80
{
protected:
  // ROM assets, unpacked into the Arena on first data()
  Asset<unsigned char, COMPRESSED> tutankhm_bank_rom;
  Asset<unsigned char, COMPRESSED> tutankhm_rom;
  Asset<unsigned char, COMPRESSED> tutankhm_snd_rom;
public:
    tutankhm();

    void start() override;
    void reset() override;

    uint8_t machineType() override { return MCH_TUTANKHM; }
    void renderAudio(int16_t *out, int n) override { sound.render(out, n); }

    unsigned char m6809_read(m6809_state *s, uint16_t addr) override;
    void m6809_write(m6809_state *s, uint16_t addr, uint8_t val) override;
    unsigned char m6809_read_opcode(m6809_state *s, uint16_t addr) override;

    void run_frame(void) override;
    void prepare_frame(void) override;
    void render_row(short row) override;
    static const Logo &logo(void);

#ifdef LED_PIN
    static const CRGB MENU_LEDS[NUM_LEDS];
    void gameLeds(CRGB *leds) override;
#endif

protected:
    // sound Z80
    unsigned char ioRead(unsigned short Addr) override;
    void ioWrite(unsigned short Addr, unsigned char Value) override;
    // unmapped pages fetch 0xff, as the old opZ80 did
    unsigned char ioFetch(unsigned short Addr) override { return 0xff; }

private:
    // Helper: convert palette byte to RGB565 (byte-swapped for SPI)
    unsigned short palette_to_rgb565(uint8_t val);

    // M6809 main CPU
    m6809_state main_cpu;

    // Video RAM (32KB bitmap, allocated from PSRAM)
    uint8_t *videoram = nullptr;

    // Render copy of the bitmap, see run_frame(). Two halves: a second 32 KB
    // block does not fit every Arena layout.
    static const uint16_t HALF_BYTES = 16384;
    uint8_t *shown[2] = {};

    // Palette cache (16 entries, pre-computed RGB565 byte-swapped)
    unsigned short palette_rgb565[16];

    // Control registers
    unsigned char irq_enable;
    unsigned char irq_toggle;   // fires IRQ every other frame
    unsigned char scroll_reg;   // scroll register at 0x8100

    // Sound CPU state (timeplt_audio clone)
    unsigned char snd_ram[1024];
    Z80Map map;

    // ROM bank select
    unsigned char bank_select;
    MemMap *main_map = nullptr;  // 6809 RAM and ROM, in the Arena
    void map_main();
    void map_bank();

    // Cached: hot path reads these per access; data() checks the cache on every call.
    const unsigned char *rom_ptr = nullptr;
    const unsigned char *bank_rom_ptr = nullptr;
    const unsigned char *snd_rom_ptr = nullptr;

    // Scroll register and palette as of the vblank IRQ, handed to the video
    // core via Seqlock (see seqlock.h), so all rows of a frame share them.
    struct VideoState {
        unsigned char scroll;
        unsigned short palette[16];
    };
    Seqlock<VideoState> vblank;
    VideoState video = {};

private:
  KonamiSound sound;
};

#endif
