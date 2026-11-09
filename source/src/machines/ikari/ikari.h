#ifndef IKARI_H
#define IKARI_H

#include "ikari_logo.h"
#include "ikari_arena_plan.h"
#include "../machineBase.h"
#include "../../emulation/seqlock.h"
#include "../../emulation/ym3526.h"
#include "../../emulation/ym3526fm.h"

// SNK Ikari Warriors, MAME set ikarijpb (Korean joystick bootleg: the
// stick also sets the rotary nibble, the player fires where he faces).
// CPU A and B: Z80 3.35 MHz sharing bg, sprite and text RAM, each starts
// the other's NMI by a read. Sound: Z80 4 MHz with two YM3526.
//
// ROT270 onto the panel, 216 columns centered in a 224 column viewport:
//   native x' (0..287) -> panel row 287 - x'
//   native y' (0..215) -> panel column y'
class ikari : public machineBase {
protected:
  // ROM assets: flash or Arena block per layout in ikari_arena_plan.h
  // (romconv), unpacked in the ctor
  ikari_rom_a_asset ikari_rom_a;
  ikari_rom_b_asset ikari_rom_b;
  ikari_rom_snd_asset ikari_rom_snd;
  ikari_chars_asset ikari_chars;
  ikari_palette_asset ikari_palette;
  ikari_bg_shadow_asset ikari_bg_shadow;
  // larger than any Arena block: flash, read per visible line
  Asset<uint32_t[32], PLAIN> ikari_bg;
  Asset<uint32_t[32], PLAIN> ikari_sp16;
  Asset<uint32_t[128], PLAIN> ikari_sp32;
  // CPU A and B step up to 9300 instructions a frame each, the sound CPU
  // a few hundred: where one ROM must stay in flash, it is the sound ROM
  static constexpr const char *ARENA_RAM[] = { "ikari_rom_a", "ikari_rom_b" };

public:
  ikari();
  uint8_t machineType() override { return MCH_IKARI; }
  const int renderWidth() override { return OUT_W; }
  const int renderBuffer() override { return OUT_W * 2 * 8; }
  void reset() override;
  void renderAudio(int16_t *out, int n) override;
  unsigned char opZ80(unsigned short Addr) override;
  unsigned char rdZ80(unsigned short Addr) override;
  void wrZ80(unsigned short Addr, unsigned char Value) override;
  void run_frame() override;
  void prepare_frame() override;
  void render_row(short row) override;
  static const Logo &logo() { return ikari_logo; }
#ifdef LED_PIN
  static void menuLeds(CRGB *leds);
  void gameLeds(CRGB *leds) override;
#endif

private:
  static const int WIDTH = 216;  // game columns
  static const int OUT_W = 224;  // panel viewport (224 or 240): game centered
  static const int MARGIN = (OUT_W - WIDTH) / 2;
  static const int NATIVE_W = 288; // native visible x, panel rows

  static const uint8_t SP16_COUNT = 50;
  static const uint8_t SP32_COUNT = 25;
  static const uint8_t SPRITES = SP16_COUNT + SP32_COUNT;
  static const uint16_t BG_BYTES = 0x800;
  static const uint16_t TX_PAGE = 0x400;   // columns 2..33
  static const uint8_t TX_EDGE_COLS = 4;  // columns 0, 1, 34, 35 from page 2
  static const uint8_t TX_ROWS = 32;

  // memory[] layout; CPU A and B see the same RAM
  static const uint16_t BG_RAM = 0x0000;   // $D000-$D7FF, mirror $D800
  static const uint16_t RAM_E000 = 0x0800; // $E000-$F7FF sprites + work, $F800 text + work
  static const uint16_t SOUND_RAM = 0x2800; // sound CPU $C000-$CFFF
  static const uint16_t RAM_END = 0x3800;
  static_assert(RAM_END <= RAMSIZE, "ikari RAM does not fit memory[]");

  static const uint8_t CPU_A = 0;
  static const uint8_t CPU_B = 1;
  static const uint8_t MAIN_CPUS = 2;
  static const uint8_t CPU_SOUND = 2;
  static const uint8_t CHIPS = 2;

  // cached Asset::data()
  const uint8_t *rom_a = nullptr;
  const uint8_t *rom_b = nullptr;
  const uint8_t *rom_snd = nullptr;
  const uint8_t *cur_rom = nullptr; // ROM of current_cpu
  const uint32_t (*chars)[8] = nullptr;
  const uint32_t (*bg_tiles)[32] = nullptr;
  const uint32_t (*sp16_gfx)[32] = nullptr;
  const uint32_t (*sp32_gfx)[128] = nullptr;
  const unsigned short *palette = nullptr;
  const unsigned short *bg_shadow = nullptr;
  uint32_t blank_chars[512 / 32] = {}; // bit set: every pen transparent

  // latches written by CPU A (scroll) and both CPUs (hardflags)
  uint16_t bg_x = 0, bg_y = 0;
  uint16_t sp16_x = 0, sp16_y = 0;
  uint16_t sp32_x = 0, sp32_y = 0;
  uint16_t hf_x = 0, hf_y = 0;
  uint8_t tx_bank = 0; // $C980: b4 char bank, b0 palette offset (test mode)
#ifdef LED_PIN
  uint8_t led_frame = 0;          // gameLeds() animation counter
  volatile uint8_t led_blast = 0; // frames left, set by the emulation core
  volatile uint8_t led_boom = 0;  // frames left, set by the emulation core
  uint8_t led_death = 0;          // frames left
  bool led_dying = false;         // player 1 dying flag, last gameLeds()
#endif

  // NMI lines: a read by the other CPU asserts, a write by the owner acks;
  // the Z80 takes NMI on the rising edge
  bool nmi_line[MAIN_CPUS] = {};
  bool nmi_pending[MAIN_CPUS] = {};
  bool irq_pending[MAIN_CPUS] = {}; // irq0_line_hold at vblank
  int32_t budget[MAIN_CPUS] = {};     // cycles owed to CPU A, B

  // sound board (emulation core): latch, status bits (MAME sound_status),
  // the chips' IRQ lines for edges, cycles owed to the sound CPU
  uint8_t sound_latch = 0;
  uint8_t sound_status = 0;
  bool ym_irq[CHIPS] = {};
  uint8_t ym_addr[CHIPS] = {}; // latched register of each chip
  bool ym_rechunk = false;     // timer control written: end the runSound() chunk
  int32_t sound_budget = 0;
  Ym3526Fm fm[CHIPS];
  Ym3526 ym[CHIPS] = {Ym3526(&fm[0]), Ym3526(&fm[1])}; // after fm[], which it points into

  // render input as of the vblank IRQ (see seqlock.h): sprite blocks,
  // bg RAM (scrolled), the text RAM the 36 x 28 map reads, scroll
  struct VideoState {
    uint8_t sp32[SP32_COUNT][4];
    uint8_t sp16[SP16_COUNT][4];
    uint8_t bg[BG_BYTES];
    uint8_t tx[TX_PAGE];
    uint8_t tx_edge[TX_EDGE_COLS][TX_ROWS];
    uint16_t bg_x, bg_y, sp16_x, sp16_y, sp32_x, sp32_y;
    uint8_t tx_bank;
  };
  Seqlock<VideoState> vblank;
  VideoState video = {};

  // prepare_frame(): visible sprites in MAME draw order (later on top)
  struct SpriteDraw {
    int16_t sx, sy;     // native screen position of pixel (0, 0)
    uint16_t code;
    uint8_t color;      // palette base of its 8 pens
    uint8_t size;       // 16 or 32
  };
  SpriteDraw spr_list[SPRITES];
  uint8_t spr_count = 0;

  static const int COVER_WORDS = (WIDTH + 31) / 32; // blitSprites() pixel bits

  void latchVideo();
  void addSprites(const uint8_t (*e)[4], uint8_t first, uint8_t last, uint16_t x0, uint16_t y0,
                  uint8_t size);
  const uint32_t *bgTile(int x, int ty, uint8_t *color) const;
  uint8_t bgIndex(int x, int u) const;
  void blitBgLine(uint16_t *dst, int x);
  void blitSprites(int x_top);
  void blitText(int x_top);
  uint16_t *stripLine(int l) const { return frame_buffer + OUT_W * l + MARGIN; }
  static uint8_t hardflagsCheck(const uint8_t *sr, uint16_t x0, uint16_t y0, uint8_t n);
  static uint8_t readIn1(unsigned keys);
  uint8_t hardflags8(uint8_t first) const;
  uint8_t hardflags7() const;
  uint8_t rdCommon(uint16_t Addr);
  uint8_t rdA(uint16_t Addr);
  uint8_t rdB(uint16_t Addr);
  void wrCommon(uint16_t Addr, uint8_t Value);
  void wrA(uint16_t Addr, uint8_t Value);
  void wrB(uint16_t Addr, uint8_t Value);
  void assertNmi(uint8_t c);
  int stepZ80(Z80 &z, int32_t limit);
  void runCpu(uint8_t c, int32_t cycles);
  uint8_t rdSound(uint16_t Addr);
  void wrSound(uint16_t Addr, uint8_t Value);
  bool soundIrq() const;
  void ymEdges();
  void ymData(uint8_t chip, uint8_t value);
  void tickYm(uint32_t cycles);
  void runSound(int32_t cycles);
};

#endif
