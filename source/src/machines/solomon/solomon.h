#ifndef SOLOMON_H
#define SOLOMON_H

#include "solomon_arena_plan.h"
#include "../mappedZ80.h"
#include "../../emulation/ay8910.h"
#include "../../emulation/seqlock.h"
#include "../../emulation/blit.h"
#include "solomon_dipswitches.h"
#include "solomon_logo.h"
#include "solomon_video.h"
#include "../../hal/video_width.h"

// ============================================================
// Solomon's Key (Tecmo 1986), MAME tecmo/solomon.cpp.
// Main Z80 4 MHz, NMI at vblank gated by e600 b0. Sound Z80
// 3.072 MHz, IM 1 IRQ 120 Hz, NMI per sound command, 3x YM2149.
// ROT0 256x224 upright: 240 columns, native x 8..247 (default),
// every 16th column dropped (SOLOMON_SCALE) or a 240 px window
// following the player (SOLOMON_SCROLL).
// ============================================================

#if defined(SOLOMON_SCALE) && defined(SOLOMON_SCROLL)
#error "SOLOMON_SCALE and SOLOMON_SCROLL are exclusive"
#endif

// memory[] layout
#define SOL_WORK_RAM    0x0000  // c000-cfff
#define SOL_FG_COLOR    0x1000  // d000-d3ff
#define SOL_FG_VIDEO    0x1400  // d400-d7ff
#define SOL_BG_COLOR    0x1800  // d800-dbff
#define SOL_BG_VIDEO    0x1c00  // dc00-dfff
#define SOL_SPRITE_RAM  0x2000  // e000-e07f
#define SOL_PALETTE_RAM 0x2080  // e400-e5ff
#define SOL_AUDIO_RAM   0x2280  // sound 4000-47ff
#define SOL_MEM_END     0x2a80
static_assert(SOL_MEM_END <= RAMSIZE, "solomon RAM does not fit");

class solomon : public mappedZ80
{
  // ROM assets: flash or Arena block per layout in solomon_arena_plan.h
  // (romconv), unpacked in the ctor
  solomon_main_rom_asset solomon_main_rom;
  solomon_audio_rom_asset solomon_audio_rom;
  solomon_fg_tiles_asset solomon_fg_tiles;
  solomon_bg_tiles_asset solomon_bg_tiles;
  solomon_sprites_asset solomon_sprites;

public:
  solomon();

  void reset() override;
  void start() override;
  uint8_t machineType() override { return MCH_SOLOMON; }
  // all voices at full volume exceed the range
  void renderAudio(int16_t *out, int n) override {
    Ay8910::renderBank(ay, out, n);
    audioClampAll(out, n, AUDIO_MAX);
  }
  const int renderWidth() override { return OUT_WIDTH; }
  const int renderBuffer() override { return OUT_WIDTH * 2 * 8; }

  unsigned char inZ80(unsigned short Port) override;
  void outZ80(unsigned short Port, unsigned char Value) override;

  void run_frame(void) override;
  void prepare_frame(void) override;
  void render_row(short row) override;
  static const Logo &logo(void) { return solomon_logo; }
#ifdef LED_PIN
  static const CRGB MENU_LEDS[NUM_LEDS];
  void gameLeds(CRGB *leds) override;
#endif

protected:
  unsigned char ioRead(unsigned short Addr) override;
  void ioWrite(unsigned short Addr, unsigned char Value) override;

private:
  // all 256 native columns where the video backend takes them (DVI)
  static constexpr int OUT_WIDTH =
      hal::fitWidth(solomon_video::NATIVE_WIDTH, solomon_video::FIT_WIDTH);

  // Render input, latched at vblank (see seqlock.h). Visible tile rows only.
  struct VideoState {
    uint8_t fg_color[solomon_video::VIS_TILES];
    uint8_t fg_video[solomon_video::VIS_TILES];
    uint8_t bg_color[solomon_video::VIS_TILES];
    uint8_t bg_video[solomon_video::VIS_TILES];
    uint8_t spr[solomon_video::SPRITE_BYTES];
  };
  Seqlock<VideoState> vblank;
  VideoState video;  // render copy, video core only

  unsigned char rdMain(unsigned short Addr);
  unsigned char rdSound(unsigned short Addr);
  void wrMain(unsigned short Addr, unsigned char Value);
  unsigned char readP1(void);
  unsigned char readSystem(void);
  unsigned char readE603(void);
  void writePalette(unsigned short offset, unsigned char value);
  void publishVideo(void);
  void prepare_frame_sprites(void);
  void followPlayer(void);
  bool nativeLines(int line);
  void drawLines(const blit::Strip &s, int dx, int line, int n);
  void outputLine(uint16_t *dst, const uint16_t *native, int line);

  uint16_t palette[256];            // RGB565 swapped, written by the emulation core
#ifdef SOLOMON_SCALE
  uint8_t x_map[solomon_video::FIT_WIDTH];  // output column -> native x
#endif
  uint8_t scroll_x = solomon_video::CROP_LEFT;  // native x of output column 0, video core only
  bool nmi_mask = false;            // e600 b0
  bool audio_irq = false;           // irq0_line_hold: pending until IFF1
  bool audio_nmi = false;           // sound command
  uint8_t sound_latch = 0;
  uint8_t ay_address[3] = {0, 0, 0};
#ifdef LED_PIN
#endif

  // Cached: hot path reads these per access; data() checks the cache on every call.
  const unsigned char *main_rom = nullptr;
  const unsigned char *audio_rom = nullptr;
  Z80Map maps[2];  // main, audio Z80
  const uint32_t (*fg_tiles)[8] = nullptr;
  const uint32_t (*bg_tiles)[8] = nullptr;
  const uint32_t (*sprites)[32] = nullptr;

  static const uint32_t AY_CLOCK = 1500000;
  static const uint8_t AY_GAIN = 4;
  Ay8910 ay[3] = {Ay8910(AY_CLOCK, AY_GAIN), Ay8910(AY_CLOCK, AY_GAIN), Ay8910(AY_CLOCK, AY_GAIN)};
};

#endif
