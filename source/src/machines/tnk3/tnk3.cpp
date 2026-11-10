#include "../../catalog.h"
#ifdef GAME_TNK3

#include "tnk3.h"
#include "tnk3_rom_a.h"
#include "tnk3_rom_b.h"
#include "tnk3_rom_snd.h"
#include "tnk3_chars.h"
#include "tnk3_bg.h"
#include "tnk3_sp16.h"
#include "tnk3_cmap.h"
#include "tnk3_dipswitches.h"

// CPU A and B: 13.4 MHz / 4, sound Z80 8 MHz / 2 per 60 Hz frame
static const int32_t MAIN_CYCLES = 3350000 / 60;
static const int32_t SOUND_CYCLES = 4000000 / 60;

// CPU A and B: ROM at 0000-bfff
static const uint16_t ROM_END = 0xc000;
// CPU A: $D000-$FFFF is memory[] 0..$2FFF (sprites, bg, text)
static const uint16_t A_RAM_START = 0xd000;
// CPU B: $C800-$EFFF is memory[] 0..$27FF (sprites, bg), own RAM at $F000
static const uint16_t B_RAM_START = 0xc800;
static const uint16_t B_OWN_START = 0xf000;
static const uint16_t TX_START = 0xf800;

// sound CPU (MAME tnk3_YM3526_sound_map)
static const uint16_t SOUND_ROM_END = 0x8000;
static const uint16_t SOUND_RAM_START = 0x8000;
static const uint16_t SOUND_RAM_END = 0x8800;

// $C800 video attributes: scroll bit 8 of bg and sprites
static const uint8_t ATTR_BG_Y8 = 0x10;
static const uint8_t ATTR_SP_Y8 = 0x08;
static const uint8_t ATTR_BG_X8 = 0x02;
static const uint8_t ATTR_SP_X8 = 0x01;

// video (MAME snk_v.cpp tnk3): bg 64x64 tiles of 8x8, SCAN_COLS, 2 bytes
// each (code, attr b5-4 code bits 9-8, b3-0 color ^ 8); scrolldx 15,
// scrolldy 8 against the visible area (native y 8..223 = panel column 0..215)
static const int BG_DX = 15;
static const uint16_t BG_WRAP = 0x1ff;
static const uint16_t BG_PALETTE = 0x080;
static const uint16_t TX_PALETTE = 0x180;
static const uint16_t TX_EDGE = 0x400; // text RAM page 2
// sprites (tnk3_draw_sprites): 16 x 16, 8 pens per color from 0x000
static const int SPR_SIZE = 16;
static const int SPR_DX = 301;
static const int SPR_DY = 7;
static const uint8_t SPR_X8 = 0x80;    // attr: x bit 8
static const uint8_t SPR_Y8 = 0x10;    // y bit 8
static const uint8_t SPR_FLIP_Y = 0x20;
static const uint8_t SPR_BANK = 0x40;  // code bit 8

#ifdef LED_PIN
// sound command of CPU A (found in play): 0xa2 cannon shot (0xa6 gun)
static const uint8_t SFX_CANNON = 0xa2;
static const uint8_t LED_CANNON_FRAMES = 12;
#endif

// Wait loops for the vblank IRQ handler (A 68 %, B 90 % of their fetches
// in attract); no cycle timers on A and B: their slice ends.
//   A $0097: bit 7,(hl) / jr nz,$0097              hl = $FC58
//   B $0098: ei / ld hl,$FE40 / bit 0,(hl) / jr nz,$0098
// The sound CPU idles in three loops (without the skips it runs every
// cycle, more than A and B together):
//   $008B: ld hl,$8108 / bit 5,(hl) / jp z,$008B   waits for a command,
//          10 + 12 + 10 cycles
//   $015E, $0871: music and effects sequencer, see soundLoopIdle()
static const uint16_t A_IDLE_PC = 0x0097;
static const uint16_t A_IDLE_FLAG = 0xfc58;
static const uint8_t A_IDLE_BUSY = 0x80;
static const uint16_t B_IDLE_PC = 0x0098;
static const uint16_t B_IDLE_FLAG = 0xfe40; // text RAM
static const uint8_t B_IDLE_BUSY = 0x01;
static const uint16_t SOUND_IDLE_PC = 0x008b;
static const uint16_t SOUND_FLAGS = 0x8108;
static const uint8_t SOUND_CMD_NEW = 0x20; // set by the IRQ handler
static const uint32_t SOUND_IDLE_PASS = 32;
static const uint16_t MUSIC_LOOP_PC = 0x015e;
static const uint16_t MUSIC_ENABLED = 0x8003;
static const uint16_t MUSIC_TIMER = 0x800c;
static const uint8_t MUSIC_CHANNELS = 11;
static const uint16_t MUSIC_EXTRA = 0x8060;
static const uint16_t FX_LOOP_PC = 0x0871;
static const uint16_t FX_BLOCKS[] = {0x8068, 0x80b8};
static const uint8_t FX_ACTIVE = 2; // offsets in a block
static const uint8_t FX_ENABLED = 3;
static const uint8_t FX_TIMER = 12;
static const uint8_t FX_CHANNELS = 8;
static const uint8_t FX_EXTRA = 72;
static const uint8_t SEQ_STRIDE = 8; // bytes per channel

tnk3::tnk3()
  : snkBoard(ym, fm, CHIPS, ROM_END, ROM_END, {A_IDLE_PC, uint16_t(A_IDLE_FLAG - A_RAM_START), A_IDLE_BUSY},
             {B_IDLE_PC, uint16_t(TX_RAM + B_IDLE_FLAG - TX_START), B_IDLE_BUSY},
             {SOUND_IDLE_PC, uint16_t(SOUND_RAM + SOUND_FLAGS - SOUND_RAM_START), SOUND_CMD_NEW,
              SOUND_IDLE_PASS, {MUSIC_LOOP_PC, FX_LOOP_PC}},
             SOUND_ROM_END),
    tnk3_rom_a(tnk3_rom_a_blob),
    tnk3_rom_b(tnk3_rom_b_blob),
    tnk3_rom_snd(tnk3_rom_snd_blob),
    tnk3_chars(tnk3_chars_blob),
    tnk3_bg(tnk3_bg_blob),
    tnk3_sp16(tnk3_sp16_blob),
    tnk3_palette(tnk3_palette_blob),
    tnk3_sprite_shadow(tnk3_sprite_shadow_blob),
    tnk3_bg_shadow(tnk3_bg_shadow_blob) {
  rom_a = tnk3_rom_a.data();
  cur_rom = rom_a;
  rom_b = tnk3_rom_b.data();
  rom_snd = tnk3_rom_snd.data();
  chars = tnk3_chars.data();
  bg_tiles = tnk3_bg.data();
  sp16_gfx = tnk3_sp16.data();
  palette = tnk3_palette.data();
  bg_shadow = tnk3_bg_shadow.data();
  sprite_shadow = tnk3_sprite_shadow.data();
  markBlankChars(tnk3_chars.size());
}

void tnk3::reset() {
  machineBase::reset();
  bg_x = bg_y = 0;
  sp_x = sp_y = 0;
  resetBoard();
}

unsigned char GAME_IRAM HAL_HOT_CODE tnk3::opZ80(unsigned short Addr) {
  if (Addr < (current_cpu == CPU_SOUND ? SOUND_ROM_END : ROM_END)) {
    return cur_rom[Addr];
  }
  return rdZ80(Addr);
}

unsigned char GAME_IRAM HAL_HOT_CODE tnk3::rdZ80(unsigned short Addr) {
  if (current_cpu == CPU_SOUND) {
    return rdSound(Addr);
  }
  if (Addr < ROM_END) {
    return (current_cpu == CPU_A ? rom_a : rom_b)[Addr];
  }

  if (current_cpu == CPU_A) {
    return Addr >= A_RAM_START ? memory[Addr - A_RAM_START] : rdA(Addr);
  }

  // CPU B
  if (Addr >= TX_START) {
    return memory[TX_RAM + Addr - TX_START];
  }
  if (Addr >= B_OWN_START) {
    return memory[B_RAM + Addr - B_OWN_START];
  }
  if (Addr >= B_RAM_START) {
    return memory[Addr - B_RAM_START];
  }
  if (Addr == 0xc000) {
    assertNmi(CPU_A);
  }
  return IN_IDLE;
}

void GAME_IRAM HAL_HOT_CODE tnk3::wrZ80(unsigned short Addr, unsigned char Value) {
  if (current_cpu == CPU_SOUND) {
    wrSound(Addr, Value);
    return;
  }
  if (Addr < ROM_END) {
    return;
  }

  if (current_cpu == CPU_A) {
    if (Addr >= A_RAM_START) {
      memory[Addr - A_RAM_START] = Value;
      return;
    }
    wrA(Addr, Value);
    return;
  }

  // CPU B
  if (Addr >= TX_START) {
    memory[TX_RAM + Addr - TX_START] = Value;
    return;
  }
  if (Addr >= B_OWN_START) {
    memory[B_RAM + Addr - B_OWN_START] = Value;
    return;
  }
  if (Addr >= B_RAM_START) {
    memory[Addr - B_RAM_START] = Value;
    return;
  }
  if (Addr == 0xc000) {
    ackNmi(CPU_B);
  }
}

// CPU A $C000-$CFFF: ports
uint8_t tnk3::rdA(uint16_t Addr) {
  switch (Addr) {
    case 0xc000:
      return readIn0();
    case 0xc100:
      return readIn1(input->buttons_get());
    case 0xc200:
      return IN1_IDLE;
    case 0xc300:
      return readIn3();
    case 0xc500:
      return TNK3_DIP_1;
    case 0xc600:
      return TNK3_DIP_2 |
             (input->demoSoundsOff() ? TNK3_DIP_DEMO_SOUNDS_OFF : TNK3_DIP_DEMO_SOUNDS_ON);
    case 0xc700:
      assertNmi(CPU_B);
      return IN_IDLE;
  }
  return IN_IDLE;
}

void tnk3::wrA(uint16_t Addr, uint8_t Value) {
  switch (Addr) {
    case 0xc400:
#ifdef LED_PIN
      if (Value == SFX_CANNON) {
        led_cannon = LED_CANNON_FRAMES;
      }
#endif
      soundCommand(Value);
      return;
    case 0xc700:
      ackNmi(CPU_A);
      return;
    case 0xc800:
      // b7 flip and b6 text bank: unused (no flip DIP, both banks equal)
      bg_y = (bg_y & 0xff) | ((Value & ATTR_BG_Y8) << 4);
      sp_y = (sp_y & 0xff) | ((Value & ATTR_SP_Y8) << 5);
      bg_x = (bg_x & 0xff) | ((Value & ATTR_BG_X8) << 7);
      sp_x = (sp_x & 0xff) | ((Value & ATTR_SP_X8) << 8);
      return;
    case 0xc900:
      sp_y = (sp_y & 0x100) | Value;
      return;
    case 0xca00:
      sp_x = (sp_x & 0x100) | Value;
      return;
    case 0xcb00:
      bg_y = (bg_y & 0x100) | Value;
      return;
    case 0xcc00:
      bg_x = (bg_x & 0x100) | Value;
      return;
  }
}

// MAME tnk3: c000 clears busy and the latch, e004 acks the command IRQ,
// e006 the YM IRQ
uint8_t GAME_IRAM tnk3::rdSound(uint16_t Addr) {
  if (Addr < SOUND_ROM_END) {
    return rom_snd[Addr];
  }
  if (Addr < SOUND_RAM_END) {
    return memory[SOUND_RAM + Addr - SOUND_RAM_START];
  }
  switch (Addr) {
    case 0xa000:
      return sound_latch;
    case 0xc000:
      sound_latch = 0;
      soundClear(SND_BUSY);
      return IN_IDLE;
    case 0xe000:
      return ymStatus(0);
    case 0xe004:
      soundClear(SND_CMD);
      return IN_IDLE;
    case 0xe006:
      soundClear(SND_YM1);
      return IN_IDLE;
  }
  return IN_IDLE;
}

void GAME_IRAM tnk3::wrSound(uint16_t Addr, uint8_t Value) {
  if (Addr >= SOUND_RAM_START && Addr < SOUND_RAM_END) {
    memory[SOUND_RAM + Addr - SOUND_RAM_START] = Value;
    return;
  }
  switch (Addr) {
    case 0xe000:
      ymAddress(0, Value);
      return;
    case 0xe001:
      ymData(0, Value);
      return;
  }
}

uint8_t tnk3::soundRam(uint16_t Addr) const {
  return memory[SOUND_RAM + Addr - SOUND_RAM_START];
}

// A sequencer pass handles each enabled channel whose timer ran out (the
// IRQ counts the timers down), then an extra channel. Without any it
// changes nothing: it rotates the enable bits back to where they were,
// stack writes put back the same bytes.
//   $015E music: 11 channels, enable word $8003, timers $800C + 8 i,
//         extra $8060; a new command ($8108 bit 5) ends the pass
//   $0871 effects: blocks at $8068 and $80B8, each active while base + 2
//         is set: 8 channels, enable byte base + 3, timers base + 12 + 8 i,
//         extra base + 72; the loop ends when both are off
bool tnk3::soundLoopIdle(uint16_t pc) const {
  if (pc == MUSIC_LOOP_PC) {
    if ((soundRam(SOUND_FLAGS) & SOUND_CMD_NEW) || soundRam(MUSIC_EXTRA)) {
      return false;
    }
    const uint16_t enabled = soundRam(MUSIC_ENABLED) | soundRam(MUSIC_ENABLED + 1) << 8;
    return channelsWait(enabled, MUSIC_TIMER, MUSIC_CHANNELS);
  }

  bool active = false;
  for (const uint16_t base : FX_BLOCKS) {
    if (!soundRam(base + FX_ACTIVE)) {
      continue;
    }
    active = true;
    if (soundRam(base + FX_EXTRA) || !channelsWait(soundRam(base + FX_ENABLED), base + FX_TIMER, FX_CHANNELS)) {
      return false;
    }
  }
  return active;
}

// every channel enabled in `enabled` (bit i: channel i) still waits
bool tnk3::channelsWait(uint16_t enabled, uint16_t timer, uint8_t channels) const {
  for (uint8_t i = 0; i < channels; i++) {
    if ((enabled >> i & 1) && !soundRam(timer + SEQ_STRIDE * i)) {
      return false;
    }
  }
  return true;
}

void tnk3::run_frame() {
  runSlices(MAIN_CYCLES, SOUND_CYCLES);
}

// the render input as the vblank IRQ sees it: only the visible bg window
void tnk3::latchVideo() {
  vblank.publish([this](VideoState &v) {
    memcpy(v.spr, memory + SPR_RAM, sizeof(v.spr));

    const uint8_t col0 = ((bg_x - BG_DX) & BG_WRAP) >> 3;
    const uint8_t row0 = (bg_y & BG_WRAP) >> 3;
    for (uint8_t c = 0; c < BG_WIN_COLS; c++) {
      const uint8_t *col = memory + BG_RAM + 2 * BG_TILES * ((col0 + c) & (BG_TILES - 1));
      const uint8_t first = BG_TILES - row0 < BG_WIN_ROWS ? BG_TILES - row0 : BG_WIN_ROWS;
      memcpy(v.bg[c], col + 2 * row0, 2 * first);
      memcpy(v.bg[c] + first, col, 2 * (BG_WIN_ROWS - first));
    }
    v.bg_col0 = col0;
    v.bg_row0 = row0;

    const uint8_t *tx = memory + TX_RAM;
    memcpy(v.tx, tx, sizeof(v.tx));
    // page 2: columns 34, 35 at rows 0, 32; columns 0, 1 at rows 30, 31
    memcpy(v.tx_edge[0], tx + TX_EDGE + 30 * TX_ROWS, 2 * TX_ROWS);
    memcpy(v.tx_edge[2], tx + TX_EDGE, 2 * TX_ROWS);
    v.bg_x = bg_x;
    v.bg_y = bg_y;
    v.sp_x = sp_x;
    v.sp_y = sp_y;
  });
}

// MAME tnk3_draw_sprites order (later on top), culled to the visible area
void tnk3::prepare_frame() {
  vblank.read(video);

  spr_count = 0;
  for (uint8_t n = 0; n < SPRITES; n++) {
    const uint8_t *s = video.spr[n];
    int sx = (video.sp_x + SPR_DX - SPR_SIZE - s[2] + ((s[3] & SPR_X8) << 1)) & BG_WRAP;
    int sy = (-video.sp_y + SPR_DY - SPR_SIZE + s[0] + ((s[3] & SPR_Y8) << 4)) & BG_WRAP;
    if (sx > 512 - SPR_SIZE) {
      sx -= 512;
    }
    if (sy > 512 - SPR_SIZE) {
      sy -= 512;
    }
    if (sx + SPR_SIZE <= 0 || sx >= NATIVE_W || sy + SPR_SIZE <= VISIBLE_Y0 || sy >= VISIBLE_Y0 + WIDTH) {
      continue;
    }

    SpriteDraw &d = spr_list[spr_count++];
    d.sx = sx;
    d.sy = sy;
    d.gfx = sp16_gfx[s[1] | ((s[3] & SPR_BANK) << 2)];
    d.color = 8 * (s[3] & 0x0f);
    d.size = SPR_SIZE;
    d.flip_y = s[3] & SPR_FLIP_Y;
  }
}

// bg map entry (code, attr) under native column x at bg plane row ty
__attribute__((always_inline)) inline const uint8_t *tnk3::bgCell(int x, int ty) const {
  const uint16_t tx = (x + video.bg_x - BG_DX) & BG_WRAP;
  const uint8_t c = ((tx >> 3) - video.bg_col0) & (BG_TILES - 1);
  const uint8_t r = (((ty & BG_WRAP) >> 3) - video.bg_row0) & (BG_TILES - 1);
  return video.bg[c][r];
}

// bg color index (color + pen, 0..255) under panel column u of native column x
uint8_t SNK_RENDER_HOT tnk3::bgIndex(int x, int u) const {
  const int ty = video.bg_y + u;
  const uint8_t *cell = bgCell(x, ty);
  const uint16_t code = cell[0] | ((cell[1] & 0x30) << 4);
  const uint32_t line = bg_tiles[code][(x + video.bg_x - BG_DX) & 7];
  return (((cell[1] & 0x0f) ^ 8) << 4) + ((line >> ((ty & 7) << 2)) & 15);
}

// One panel line = native column x of the 512 x 512 bg plane, walked along
// native y a tile (one word of 8 pens) at a time
__attribute__((optimize("O2"))) void SNK_RENDER_HOT tnk3::blitBgLine(uint16_t *dst, int x) {
  const int px = (x + video.bg_x - BG_DX) & 7;
  int ty = video.bg_y;
  for (int u = 0; u < WIDTH;) {
    const uint8_t *cell = bgCell(x, ty);
    const uint16_t code = cell[0] | ((cell[1] & 0x30) << 4);
    const unsigned short *colors = palette + BG_PALETTE + (((cell[1] & 0x0f) ^ 8) << 4);

    int i = ty & 7;
    uint32_t p = bg_tiles[code][px] >> (i << 2);
    const int n = 8 - i < WIDTH - u ? 8 - i : WIDTH - u;
    for (int k = 0; k < n; k++, p >>= 4) {
      *dst++ = colors[p & 15];
    }
    u += n;
    ty += n;
  }
}

// layers bottom to top: bg, sprites, text; main.cpp zeroes the margins
void SNK_RENDER_HOT tnk3::render_row(short row) {
  const int x_top = NATIVE_W - 1 - 8 * row; // native x of strip line 0
  for (int l = 0; l < 8; l++) {
    blitBgLine(stripLine(l), x_top - l);
  }
  blitSprites(x_top);
  blitText(x_top, video.tx, video.tx_edge, 0, TX_PALETTE, TX_COLOR_FROM_CODE);
}

#ifdef LED_PIN
// logo colors: letter face, its shades, the maroon outline
static const CRGB TNK3_LED_FACE = CRGB(0xe0d2d2);
static const CRGB TNK3_LED_LIGHT = CRGB(0xbc9d9d);
static const CRGB TNK3_LED_SHADE = CRGB(0x795656);
static const CRGB TNK3_LED_OUTLINE = CRGB(0x511f1f);
static const int LED_CENTER = NUM_LEDS / 2;

// outline at the ends, face in the middle
void tnk3::menuLeds(CRGB *leds) {
  static const CRGB menu_leds[NUM_LEDS] = {TNK3_LED_OUTLINE, TNK3_LED_SHADE, TNK3_LED_LIGHT, TNK3_LED_FACE,
                                           TNK3_LED_LIGHT,   TNK3_LED_SHADE, TNK3_LED_OUTLINE};
  memcpy(leds, menu_leds, NUM_LEDS * sizeof(CRGB));
}

// menu colors; a cannon shot flashes the face color out from the center
void tnk3::gameLeds(CRGB *leds) {
  menuLeds(leds);
  if (!led_cannon) {
    return;
  }
  const uint8_t left = --led_cannon;
  const int radius = (LED_CANNON_FRAMES - left) / 3;
  for (int i = 0; i < NUM_LEDS; i++) {
    if (abs(i - LED_CENTER) <= radius) {
      nblend(leds[i], TNK3_LED_FACE, left * 20);
    }
  }
}
#endif

#endif // GAME_TNK3
