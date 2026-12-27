#ifndef TRACKFLD_BOARD_H
#define TRACKFLD_BOARD_H

#include "../../hal/video_width.h"
#include "../mappedZ80.h"
#include "../../emulation/sn76489.h"
#include "../../emulation/vlm5030.h"
#include "../../emulation/speech_ring.h"
#include "../../emulation/dc_block.h"
#include "../../emulation/seqlock.h"
#include "../../emulation/blit.h"
#include "../../cpus/m6809/m6809.h"

// Konami sports hardware (1983/84), shared by Track & Field (MAME
// konami/trackfld.cpp) and Hyper Sports (konami/hyperspt.cpp): KONAMI-1 6809
// at 1.536 MHz, 64x32 tilemap with row scroll, 16x16 sprites, vblank IRQ;
// sound board (trackfld_a.cpp) Z80 at 3.58 MHz with SN76489A, 8-bit DAC and
// VLM5030. The game classes own the ROM assets, the memory maps and I/O.
//
// ROT0 256x224, shown at 240x224: native x 8..247 -> column x - 8, native
// y 16..239 -> galagino row y - 16 + 32.

struct TrackfldBoardConfig {
  uint16_t lines, vblank_line;
  uint16_t cycles_per_line;     // main CPU
  uint16_t idle_pc;             // main CPU's task queue wait, see main_idle()
  uint8_t idle_ptr_dp;          // direct page address of its slot pointer
  uint16_t vram_ofs, cram_ofs;  // tile RAM in memory[]
  uint16_t tile_bank[4];        // tile code offset by attribute bits 7-6
  uint16_t vlm_st, vlm_rst;     // address lines on the VLM5030's ST and RST pins
};

// ROM data of a game (romconv), pointers into its assets
struct TrackfldBoardRoms {
  const uint8_t *vlm;
  const uint32_t (*tiles)[8];
  const uint32_t (*sprites)[32];
  const unsigned short (*tile_cmap)[16];
  const unsigned short (*spr_cmap)[16];
  const uint16_t *spr_transp;   // per color: mask of the clear pens
};

class trackfldBoard : public mappedZ80 {
public:
  void renderAudio(int16_t *out, int n) override;
  const int renderWidth() override { return OUT_WIDTH; }
  const int renderBuffer() override { return OUT_WIDTH * 2 * 8; }

  unsigned char m6809_read_opcode(m6809_state *s, uint16_t addr) override;

  void reset() override;
  void run_frame(void) override;
  void prepare_frame(void) override;
  void render_row(short row) override;

protected:
  static constexpr int NATIVE_WIDTH = 256;
  // 240 columns: native x 8..247; 256 (DVI): all
  static constexpr int OUT_WIDTH = hal::fitWidth(NATIVE_WIDTH, 240);
  static constexpr int CROP = (NATIVE_WIDTH - OUT_WIDTH) / 2;
  static const int VIS_LINES = 224;
  static const int FIRST_ROW = 32;  // line 0 on panel line 32, centered in 288
  static const int FIRST_TILE_ROW = 2;  // native y 16
  static const int VIS_TILE_ROWS = 28;
  static const int SPRITE_RAM_BYTES = 0xc0;

  // Render input, latched at vblank (see seqlock.h). Visible tile rows only.
  struct VideoState {
    uint8_t vram[VIS_TILE_ROWS * 64];
    uint8_t cram[VIS_TILE_ROWS * 64];
    uint16_t scroll[VIS_TILE_ROWS];
    uint8_t spr[SPRITE_RAM_BYTES];  // in the game's format
  };

  explicit trackfldBoard(const TrackfldBoardConfig &config);
  void attach(const TrackfldBoardRoms &roms) { rom = roms; }

  // per game, at most once per line
  virtual void map_main() = 0;                    // main CPU's RAM and ROM pages
  virtual void latch_rows(VideoState &s) = 0;     // scroll and sprite RAM
  virtual void add_sprites() = 0;                 // add_sprite() in drawing order
  virtual void run_sound_line() = 0;              // sound Z80, one line

  void add_sprite(int x, int y, uint16_t code, uint8_t attr);
  void latch_w(uint8_t bit, bool q);
  bool take_sound_irq();          // true: still pending
  uint32_t sound_timer() const;
  bool speech_busy();
  void vlm_pins(uint16_t addr);

  MemMap *main_map;          // in the Arena
  VideoState video;          // render copy, video core only
  uint8_t soundlatch = 0, sn_latch = 0;
  uint8_t dac = 0x80;
  Vlm5030 vlm;
  Sn76489 sn[1] = {Sn76489(Sn76489::INC_1789KHZ, Sn76489::HOLD_SHORT_NOTES)};

private:
  void publish_video();
  bool main_idle();
  bool in_idle_loop() const;
  void vlm_catch_up();
  void dac_tick();
  void drawTiles(const blit::Strip &strip, int trow);
  void drawSprites(const blit::Strip &strip);

  const TrackfldBoardConfig cfg;
  TrackfldBoardRoms rom = {};
  Seqlock<VideoState> vblank;

  m6809_state main_cpu;
  uint32_t main_cycles = 0;  // 6809 cycles since reset, timeline for VLM and timer
  bool irq_mask = false;     // LS259 Q7, holds the vblank IRQ until cleared
  bool irq_line = false;
  bool sound_q = false;      // LS259 Q1, Z80 IRQ on its rising edge
  bool snd_irq = false;      // Z80 IRQ held until taken (HOLD_LINE)

  // DAC: sampled at 24 kHz on the emulation core, DC blocked on render
  uint16_t dac_acc = 0;
  SpeechRing dac_ring;
  DcBlock dac_dc;

  // VLM5030: one sample per 440 chip clocks
  uint32_t vlm_next = 0;
  SpeechRing speech;
};

#endif
