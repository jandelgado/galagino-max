#ifndef MCR_BOARD_H
#define MCR_BOARD_H

#include "../mappedZ80.h"
#include "../../emulation/seqlock.h"
#include "../../emulation/z80ctc.h"
#include "mcr_ssio.h"

// Bally Midway MCR (MAME midway/mcr.cpp, mcr_m.cpp, mcr_v.cpp): main Z80
// with IM 2 interrupts from a Z80 CTC, Super Sound I/O board (mcr_ssio.h),
// 9 bit palette, 512x480 interlaced screen at 30 Hz, shown at half
// resolution. One run_frame() is one 60 Hz field: CTC trg2 every field,
// trg3 (the game's frame IRQ) every second field, main and sound CPU
// interleaved in 240 slices.
//
//   mcrBoard     CPUs, CTC, SSIO, palette, inputs, video latch
//     tron       90010 CPU board: memory map, ROT90 video (shollow)
//     mcr91490   91490 CPU board + 91464 sprites (dotron, tapper)
//
// The CPU board maps the main CPU in start() (after mcrBoard::start()) and
// handles its unmapped accesses; the game supplies the inputs.

// memory[] offsets, the same on both CPU boards
#define MCR_MEM_NVRAM   0x0000  // 2 KB
#define MCR_MEM_SPRITES 0x0800  // 512 bytes
#define MCR_MEM_VIDEO   0x0a00  // 2 KB
#define MCR_MEM_SSIO    0x1200  // SSIO 8000-83ff
#define MCR_MEM_END     (MCR_MEM_SSIO + McrSsio::RAM_SIZE)
static_assert(MCR_MEM_END <= RAMSIZE, "MCR RAM does not fit");

class mcrBoard : public mappedZ80 {
public:
  unsigned char inZ80(unsigned short Port) override;
  void outZ80(unsigned short Port, unsigned char Value) override;

  void reset() override;
  void start() override;
  void run_frame(void) override;
  void prepare_frame(void) override;
  void renderAudio(int16_t *out, int n) override;

protected:
  // per game constants
  struct Layout {
    int main_cycles;          // per 60 Hz field
    uint16_t sound_rom_size;  // SSIO ROM
    // frame wait loop: a pass is charged as wait_cycles, not stepped, while
    // the NVRAM flag at wait_flag is 0. wait_cycles 0: no such loop.
    uint16_t wait_pc, wait_flag;
    uint8_t wait_cycles;
    uint8_t ctc_batch;        // main CPU cycles per CTC update, 1 = every instruction
  };

  static const uint16_t NVRAM_MASK = 0x07ff;
  static const int TILE_COLS = 32;  // native X / 8
  static const int TILE_ROWS = 30;  // native Y / 8
  static const int TILE_BYTES = TILE_COLS * TILE_ROWS * 2;
  static const int SPRITE_COUNT = 128;
  static const int SPRITE_BYTES = SPRITE_COUNT * 4;
  static const int COLORS = 64;

  // ssio_gain: romconv's duty gain table of the game's SSIO PROM
  mcrBoard(const Layout &layout, const uint8_t *ssio_gain);

  // SSIO input ports 0-4 (mirror 0x18), per-field control state
  virtual uint8_t read_input(uint8_t n) { return 0xff; }
  virtual void update_controls() { }

  // Render input, latched where MAME draws the 30 Hz frame (see seqlock.h).
  struct VideoState {
    uint8_t tiles[TILE_BYTES];
    uint8_t sprites[SPRITE_BYTES];
    uint16_t pal[COLORS];  // RGB565, byte swapped
  };
  VideoState video;  // render copy, video core only, read by prepare_frame()

  McrSsio ssio;
  Z80Map maps[2];  // main, sound CPU
  uint16_t palette9[COLORS] = {};  // 9 bit xRBG from palette writes
  uint8_t led_flash = 0;  // frames left, set by a new sound command

  // cached Asset::data(), set by the game's constructor
  const unsigned char *main_rom = nullptr;
  const unsigned char *sound_rom = nullptr;

private:
  void publish_video();

  const Layout &layout;
  const uint8_t *ssio_gain;
  Seqlock<VideoState> vblank;
  Z80Ctc ctc;
  bool odd_field = false;
  uint8_t last_command = 0;
  int main_debt = 0;
  int ctc_pending = 0;  // main CPU cycles not yet given to the CTC
};

#endif
