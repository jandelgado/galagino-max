#ifndef NAMCO_SUPERPAC_BOARD_H
#define NAMCO_SUPERPAC_BOARD_H

#include "../machineBase.h"
#include "../namcoio.h"
#include "../../cpus/m6809/m6809.h"
#include "../../emulation/any_asset.h"
#include "../../emulation/blit.h"
#include "../../emulation/mem_map.h"
#include "../../emulation/namco_wsg.h"
#include "../../emulation/seqlock.h"

// Namco "Super Pac-Man" board as MAME mappy.cpp runs it for mappy, todruaga,
// digdug2 and motos: 2x MC6809E @ 1.536 MHz (main + sound/sub), WSG 15XX 8
// voices, two Namco custom I/O chips, tilemap 36x60 with scroll and 2x2 fixed
// columns, 64 sprites 16x16 4bpp. The game hands in its ROMs, graphics, I/O
// chips and DIPs.
//
// memory[] (RAMSIZE 16 KB), offsets = main CPU addresses up to 0x27FF:
//   0x0000-0x0FFF  VRAM (tiles 0x000-0x7FF, attributes 0x800-0xFFF)
//   0x1000-0x27FF  main work RAM with the sprite tables
//                  (code/color 0x1780, Y/X 0x1F80, flags 0x2780)
//   0x2800-0x2BFF  shared RAM, main 0x4000-0x43FF = sub 0x0000-0x03FF;
//                  its first 0x40 bytes are the WSG registers
#define NAMCO_SUPERPAC_SHARED_OFF 0x2800

class namcoSuperPacBoard : public machineBase {
public:
  signed char useVideoHalfRate() override { return 1; }

  void reset() override;

  unsigned char m6809_read(m6809_state *s, uint16_t addr) override;
  void m6809_write(m6809_state *s, uint16_t addr, uint8_t val) override;
  unsigned char m6809_read_opcode(m6809_state *s, uint16_t addr) override;

  void run_frame(void) override;
  void prepare_frame(void) override;
  void render_row(short row) override;

  void renderAudio(int16_t *out, int n) override {
    wsg.render(memory + NAMCO_SUPERPAC_SHARED_OFF, board.wavetable, wsg_enable != 0, out, n);
    audioShiftRight(out, n, 1);
  }

protected:
  // Namco custom I/O chip type: chip 0 reads coins, stick and buttons,
  // chip 1 the DIPs
  enum IoChip : uint8_t { IO_58XX, IO_56XX };

  enum Stick : uint8_t {
    STICK_2WAY,  // left / right only (mappy)
    STICK_4WAY,
  };

  // "LDA flag / BEQ loop" a CPU waits in for the other CPU or its IRQ (MAME
  // dasm): stepping it is wasted. DIRECT: flag is the low byte, DP the high.
  enum FlagMode : uint8_t { EXTENDED, DIRECT };
  struct IdleLoop {
    uint16_t pc;
    uint16_t flag;
    FlagMode mode;
  };

  // ROMs, graphics and wiring of a game on this board
  struct Board {
    AssetRef<unsigned char> romMain;          // main CPU, mainRomBase-0xFFFF
    AssetRef<unsigned char> romSub;           // sub CPU, 0xE000-0xFFFF
    AssetRef<unsigned short[8]> tilemap;      // 8x8 2bpp cells
    AssetRef<uint32_t[32]> sprites;           // 16x16 4bpp cells
    AssetRef<unsigned short[16]> colormapSprites;
    const unsigned short (*cmapTiles)[4];
    const unsigned short (*cmapPrio)[4];      // second pass, color 0 transparent
    const signed char (*wavetable)[32];
    uint16_t mainRomBase;
    uint8_t spriteColorMask;                  // color groups - 1
    uint8_t spriteCodeMask;
    IoChip chip0, chip1;
    Stick stick;
    uint8_t dsw0, dsw1, dsw2;
    uint8_t dsw1DemoSounds;                   // DSW1 bit cleared when demo sounds are off
    IdleLoop mainIdle, subIdle;
  };

  explicit namcoSuperPacBoard(const Board &b);

  // DIP switch port of chip 1 (4 bits, active low); digdug2 adds its drill
  virtual uint8_t dipPort(uint8_t port);

private:
  static const uint16_t SPRITE_TAB_SIZE = 0x80;

  void map_cpus(void);
  void io_chips_reset(void);
  void mainlatch_w(uint16_t addr);
  bool poll_idle(m6809_state &cpu, const IdleLoop &loop);
  uint8_t io_in(uint8_t chip, uint8_t port);
  uint8_t stickPort(unsigned int keys) const;

  void blit_tile(const blit::Strip &strip, unsigned short idx, short x, char prio);
  void blit_sprite(const blit::Strip &strip, unsigned char s);
  void render_tiles(const blit::Strip &strip, short row, char prio);

  const Board board;
  AnyAsset<unsigned char> romMainAsset;
  AnyAsset<unsigned char> romSubAsset;
  AnyAsset<unsigned short[8]> tilemapAsset;
  AnyAsset<uint32_t[32]> spritesAsset;
  AnyAsset<unsigned short[16]> colormapSpritesAsset;

  const unsigned short (*tiles)[8];
  const uint32_t (*sprites)[32];
  const unsigned short (*cmap_sprites)[16];

  m6809_state main_cpu;
  m6809_state sub_cpu;

  // RAM and ROM pages of each CPU, in the Arena after the assets
  struct CpuMaps {
    MemMap main, sub;
  };
  CpuMaps *maps;

  NamcoIO io[2];
  unsigned char dipmux_sel;      // LS157: 0 = DSW2 low nibble, 1 = high

  // mainlatch LS259 at 0x5000 main / 0x2000 sub (A0 = data):
  // Q0 sub irq mask, Q1 main irq mask, Q2 flip (ignored),
  // Q3 sound enable, Q4 !reset namcoio, Q5 !reset sub CPU
  unsigned char main_irq_mask, sub_irq_mask;
  unsigned char wsg_enable;
  unsigned char sub_reset, io_reset;

  unsigned char scroll;          // 0x3800-0x3FFF: offset >> 3

  // Sprite tables + scroll latched at vblank, so one screen never mixes
  // two emulated frames. Tile RAM stays live: the games set scroll once
  // per screen (MAME: only 0 and 32 seen), no smooth scroll.
  struct VideoState {
    unsigned char tab1[SPRITE_TAB_SIZE];   // code, color
    unsigned char tab2[SPRITE_TAB_SIZE];   // Y, X
    unsigned char tab3[SPRITE_TAB_SIZE];   // flags, enable/X msb
    unsigned char scroll;
  };
  Seqlock<VideoState> vblank;
  VideoState video = {};

  Namco15xx wsg;
};

#endif
