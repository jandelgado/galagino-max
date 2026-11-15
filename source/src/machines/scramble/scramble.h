#ifndef SCRAMBLE_H
#define SCRAMBLE_H

#include "scramble_dipswitches.h"

#include "../tileaddr.h"
#include "../mappedZ80.h"
#include "../../emulation/ay8910.h"
#include "../../emulation/ay_log.h"
#include "../../emulation/seqlock.h"

// ============================================================
// Scramble (Konami 1981) memory map:
// Main CPU (Z80 @ 3.072 MHz):
//   0x0000-0x3fff: ROM (16KiB)      (0x4000)
//   0x4000-0x47ff: RAM (2KiB)       (0x0800)
//   0x4800-0x4bff: Video RAM (1KiB) (0x0400)
//   0x4c00-0x4fff: Video RAM mirror (0x0400)
//   0x5000-0x503f: Attributes RAM   (0x0040)
//   0x5040-0x505f: Sprite RAM       (0x0020)
//   0x5060-0x507f: Bullet RAM       (0x0020)
//   0x5080-0x50ff: RAM              (0x0080)
//   0x6801-0x6801: NMI           galaxold_nmi_enable_w
//   0x6802-0x6802: Coin Counter  galaxold_coin_counter_w
//   0x6803-0x6803: Blue background enable
//   0x6804-0x6804: Stars Enable  galaxold_stars_enable_w
//   0x6806-0x6806: Flip Screen X galaxold_flip_screen_x_w
//   0x6807-0x6807: Flip Screen Y galaxold_flip_screen_y_w
//   0x7000-0x7000: Watchdog      reset_r
//   0x7800-0x7800: Watchdog      reset_r
//   0x8100-0x8103: PPI0          read/write
//   0x8110-0x8113: PPI0 mirror   read
//   0x8200-0x8203: PPI1          read/write
//
// Audio CPU (Z80 @ 1.78975 MHz):
//   0x0000-0x2fff: ROM (12KiB) - scramble only uses 3 x 2Kib = 6KiB
//   0x8000-0x8fff: Sound RAM (4Kib)
//   0x9000-0x9fff: Audio filters - not used by scramble
//   
// IO: mask 0x00ff
//   0x0010-0x0010: AY8910 1 address_w
//   0x0020-0x0020: AY8910 1 data_r/data_w
//   0x0040-0x0040: AY8910 2 address_w
//   0x0080-0x0080: AY8910 2 data_r/data_w
//
// ============================================================

class scramble : public mappedZ80
{
protected:
  // ROM assets, unpacked into the Arena on first data()
  Asset<unsigned char, COMPRESSED> scramble_audio_rom;
  Asset<unsigned char, COMPRESSED> scramble_main_rom;
  Asset<uint32_t[16], COMPRESSED> scramble_spritemap;
  Asset<unsigned short[8], COMPRESSED> scramble_tilemap;
public:
  scramble();
  // RAM pointers need `memory`, which init() sets after the ctor
  void init(Input *input, unsigned short *framebuffer, sprite_S *spritebuffer, unsigned char *memorybuffer) override;

  uint8_t machineType() override { return MCH_SCRAMBLE; }
  void renderAudio(int16_t *out, int n) override {
    aylog.play(out, n, [this](const uint8_t *regs, int16_t *slice, int count) {
      applyFilters(regs);
      Ay8910::renderBank(ay, regs, slice, count);
    });
  }
  void start() override;

  unsigned char inZ80(unsigned short Port) override;
  void outZ80(unsigned short Port, unsigned char Value) override;

  void run_frame(void) override;
  void prepare_frame(void) override;
  void render_row(short row) override;
  static const Logo &logo(void);

#ifdef LED_PIN
  static const CRGB MENU_LEDS[NUM_LEDS];
  void gameLeds(CRGB *leds) override;
#endif

protected:
  unsigned char ioRead(unsigned short Addr) override;
  void ioWrite(unsigned short Addr, unsigned char Value) override;
  unsigned char ioFetch(unsigned short Addr) override { return 0x00; }  // no opcode outside the ROM: NOP

  void mapBoard(const unsigned char *mainRom, unsigned short mainRomSize, const unsigned char *audioRom,
                unsigned char *audioRam);
  Z80Map maps[2];  // main, audio CPU

  void blit_tile(short row, char col) override;
  void blit_sprite(short row, unsigned char s) override;
  void blit_tile_scroll(short row, signed char col, unsigned char scroll);

  unsigned char ignoreFireButton;
  unsigned char sound_latch;
  unsigned char ay_port;
  unsigned char snd_irq_state;
  unsigned char snd_irq_last = 0;
  unsigned long snd_icnt = 0;

  // Filter board: the sound CPU writes 0x9000 + select, two bits per voice pick the
  // capacitors of its RC low-pass. The select goes through the AY log as three extra
  // registers behind the chips'.
  static const int FILTER_LO = 2 * Ay8910::REG_COUNT;
  static const int FILTER_HI = FILTER_LO + 1;
  static const int FILTER_ON = FILTER_LO + 2;

  // AY writes with their time in the frame, plus the filter select
  AyLog<FILTER_ON + 1> aylog;

  void filterWrite(unsigned short select);

  unsigned short protectionState = 0;
  unsigned char  protectionResult = 0;

  uint8_t gfx_bank[4] = {0x00,0x00,0x00,0x00};
  uint8_t gfx_scroll;
  unsigned char background_enable = 0;

  // Bullet rendering (8 bullets)
  short bullet_x[8], bullet_y[8];
  unsigned char bullet_active;  // bitmask of active bullets

  // Starfield
  void stars_init(void);

  static constexpr unsigned short SCRAMBLE_MAX_STARS = 256;
  struct star_entry {
    unsigned char x;       // 0-255 horizontal position (landscape)
    unsigned char y;       // 0-255 vertical position (landscape)
    unsigned short color;  // RGB565 byte-swapped
  };
  star_entry stars[SCRAMBLE_MAX_STARS];

  int star_count = 0;
  int stars_frame_counter = 0;
  int stars_index = 2;
  unsigned char stars_enabled = 0;

private:
  unsigned short rgb_to_swapped565(unsigned char r, unsigned char g, unsigned char b);

  static constexpr unsigned short CPU1_ROM_SIZE = 0x4000;
  static constexpr unsigned short CPU2_ROM_SIZE = 0x2000;

  static constexpr unsigned short CPU1_RAM_ADDR    = 0x4000;
  static constexpr unsigned short CPU1_VRAM_ADDR   = 0x4800;
  static constexpr unsigned short CPU1_ATTR_ADDR   = 0x5000;
  static constexpr unsigned short CPU1_SPRITE_ADDR = 0x5040;
  static constexpr unsigned short CPU1_BULLET_ADDR = 0x5060;
  static constexpr unsigned short CPU1_RAM2_ADDR   = 0x5080;
  static constexpr unsigned short CPU1_OBJRAM_ADDR = CPU1_ATTR_ADDR;

  static constexpr unsigned short CPU1_RAM_SIZE    = 0x0800;
  static constexpr unsigned short CPU1_VRAM_SIZE   = 0x0400;
  static constexpr unsigned short CPU1_ATTR_SIZE   = 0x0040;
  static constexpr unsigned short CPU1_SPRITE_SIZE = 0x0020;
  static constexpr unsigned short CPU1_BULLET_SIZE = 0x0020;
  static constexpr unsigned short CPU1_RAM2_SIZE   = 0x0080;
  static constexpr unsigned short CPU1_OBJRAM_SIZE = CPU1_ATTR_SIZE + CPU1_SPRITE_SIZE + CPU1_BULLET_SIZE + CPU1_RAM2_SIZE;

  static_assert(CPU1_OBJRAM_SIZE == 0x0100, "CPU1_OBJRAM_SIZE is wrong");

  static constexpr unsigned short CPU1_RAM_OFFSET    = 0x0000;
  static constexpr unsigned short CPU1_VRAM_OFFSET   = CPU1_RAM_OFFSET    + CPU1_RAM_SIZE;
  static constexpr unsigned short CPU1_ATTR_OFFSET   = CPU1_VRAM_OFFSET   + CPU1_VRAM_SIZE;
  static constexpr unsigned short CPU1_SPRITE_OFFSET = CPU1_ATTR_OFFSET   + CPU1_ATTR_SIZE;
  static constexpr unsigned short CPU1_BULLET_OFFSET = CPU1_SPRITE_OFFSET + CPU1_SPRITE_SIZE;
  static constexpr unsigned short CPU1_RAM2_OFFSET   = CPU1_BULLET_OFFSET + CPU1_BULLET_SIZE;
  static constexpr unsigned short CPU1_MEM_FREE      = CPU1_RAM2_OFFSET   + CPU1_RAM2_SIZE;
  static constexpr unsigned short CPU1_OBJRAM_OFFSET = CPU1_ATTR_OFFSET;

  static constexpr unsigned short CPU2_RAM_ADDR      = 0x8000;

  static constexpr unsigned short CPU2_RAM_SIZE      = 0x1000;

  static constexpr unsigned short CPU2_RAM_OFFSET    = CPU1_MEM_FREE;
  static constexpr unsigned short CPU2_MEM_FREE      = CPU2_RAM_OFFSET    + CPU2_RAM_SIZE;

  static constexpr unsigned short CPU2_FILTER_ADDR   = 0x9000; // hardware sound filter, not RAM
  static constexpr unsigned short CPU2_FILTER_SIZE   = 0x1000;

  unsigned char *cpu_ram;
  unsigned char *video_ram;
  unsigned char *attribute_ram;
  unsigned char *sprite_ram;
  unsigned char *bullet_ram;
  unsigned char *cpu_ram2;
  unsigned char *obj_ram;

  unsigned char *cpu2_ram;

  static_assert(CPU2_MEM_FREE <= RAMSIZE, "RAMSIZE is too low");

protected:
  // Tiles, scroll/color attributes, sprites and bullets as of the main CPU's
  // vblank NMI, handed to the video core via Seqlock (see seqlock.h).
  // prepare_frame()/render read video.*, never live RAM. Tile RAM is
  // included: the game rewrites the tile row that just left the left edge,
  // and a snapshot scroll 1-2 frames behind live tiles would show it there.
  struct VideoState {
    unsigned char vram[CPU1_VRAM_SIZE];
    unsigned char attr[CPU1_ATTR_SIZE];
    unsigned char sprite[CPU1_SPRITE_SIZE];
    unsigned char bullet[CPU1_BULLET_SIZE];
  };
  Seqlock<VideoState> vblank;
  VideoState video = {};

private:

  static constexpr int AY1_ADDR_PORT = 0x10;
  static constexpr int AY2_ADDR_PORT = 0x40;
  static constexpr int AY1_DATA_PORT = 0x20;
  static constexpr int AY2_DATA_PORT = 0x80;
  static constexpr int AY1_OFFSET = 0x00;
  static constexpr int AY2_OFFSET = 0x10;


private:
  void applyFilters(const uint8_t *regs);

  uint16_t filterSelect = 0;
  uint8_t filterOn = 0;

  static const uint8_t AY_INC = 8;
  static const uint8_t AY_GAIN = 7;
  Ay8910 ay[2] = {Ay8910(AY_INC, AY_GAIN), Ay8910(AY_INC, AY_GAIN)};
};
#endif
