#include "../../catalog.h"
#ifdef GAME_IKARI

#include "ikari.h"
#include "ikari_rom_a.h"
#include "ikari_rom_b.h"
#include "ikari_rom_snd.h"
#include "ikari_chars.h"
#include "ikari_bg.h"
#include "ikari_sp16.h"
#include "ikari_sp32.h"
#include "ikari_cmap.h"
#include "ikari_dipswitches.h"

static const uint16_t ROM_END = 0xc000; // CPU A, B and sound: ROM at 0000-bfff
static const uint16_t BG_START = 0xd000;
static const uint16_t BG_MASK = 0x07ff; // $D000-$D7FF, mirror $D800
static const uint16_t RAM_START = 0xe000;

// CPU A and B: 13.4 MHz / 4 per 60 Hz frame
static const int32_t MAIN_CYCLES = 3350000 / 60;

// Wait loops for the vblank IRQ handler; stepping them is wasted host time
// (A 54 %, B 66 %, sound 96 % of their fetches in play). A and B have no
// cycle timers: their slice ends. Sound passes are charged in cycles (the
// YM timers run on them).
//   A $0097: bit 7,(hl) / jr nz,$0097        hl = $FC40
//   B $0095: ei / ld hl,$FEC0 / bit 0,(hl) / jr nz,$0095
//   S $00A0: ld a,(hl) / or a / jp z,$00A0   hl = $C0A9, 7 + 4 + 10 cycles
static const uint16_t A_IDLE_PC = 0x0097;
static const uint16_t A_IDLE_FLAG = 0xfc40;
static const uint8_t A_IDLE_BUSY = 0x80;
static const uint16_t B_IDLE_PC = 0x0095;
static const uint16_t B_IDLE_FLAG = 0xfec0;
static const uint8_t B_IDLE_BUSY = 0x01;
static const uint16_t SOUND_IDLE_PC = 0x00a0;
static const uint16_t SOUND_IDLE_FLAG = 0xc0a9;
static const uint8_t SOUND_IDLE_BUSY = 0xff;
static const uint32_t SOUND_IDLE_PASS = 21;

// hardflags: sprites 0..49 of the sp16 block at $E800, 4 bytes each
static const uint16_t HF_SPRITES = 0x0800;
static const uint16_t HF_NEAR = 0x20;
static const uint16_t HF_WRAP = 0x1ff;
static const uint8_t HF_SPRITE_MSB_X = 0x80; // sprite byte 3: x bit 8
static const uint8_t HF_SPRITE_MSB_Y = 0x10; // y bit 8
static const uint8_t HF_MSB_X = 0x80;        // $CD80
static const uint8_t HF_MSB_Y = 0x40;
static const uint8_t HF7_FIRST = 6 * 8;

// video (MAME snk_v.cpp ikari): bg 32x32 tiles of 16x16, SCAN_COLS, 2 bytes
// each (code, attr b1-0 code bits 9-8, b6-4 color); scrolldx 15, scrolldy 8
// against the visible area (native y 8..223 = panel column 0..215)
static const int BG_DX = 15;
static const uint16_t BG_WRAP = 0x1ff;
static const uint8_t BG_ROWS = 32;
static const uint16_t BG_PALETTE = 0x100;
static const uint16_t TX_RAM = 0x1800;  // $F800 in RAM_E000
static const uint16_t TX_PALETTE = 0x180;
static const uint8_t TX_BANK_CHARS = 0x10; // $C980 (MAME ikari_unknown_video_w)
static const uint8_t TX_BANK_PALETTE = 0x01;
static const uint16_t TX_BANK_SIZE = 0x100;
static const uint8_t SP16_BASE = 0x00;  // sprite palette bases
static const uint8_t SP32_BASE = 0x80;

// sound Z80 8 MHz / 2, both YM3526 on the same clock: one CPU cycle is
// one chip cycle
static const int32_t SOUND_CYCLES = 4000000 / 60;
static const uint16_t SOUND_RAM_START = 0xc000;
static const uint16_t SOUND_RAM_END = 0xd000;
// sound_status acks at $F800: a low bit 4..7 clears status bit 0..3
static const uint8_t SND_ACK_SHIFT = 4;
static const uint8_t SND_BITS = 0x0f;

#ifdef LED_PIN
// sound commands of CPU A (found in play): 0x84 grenade thrown, 0x93 its
// blast, 0x90 big explosion (tank shell, tank, building)
static const uint8_t SFX_BLAST = 0x93;
static const uint8_t SFX_BOOM = 0x90;
static const uint8_t LED_BLAST_FRAMES = 18;
static const uint8_t LED_BOOM_FRAMES = 24;
// player 1 state: b7 set from the hit until the respawn
static const uint16_t P1_STATE = 0x1db4; // $FDB4, offset in RAM_E000
static const uint8_t P1_DYING = 0x80;
static const uint8_t LED_DEATH_FRAMES = 112;
static const uint8_t LED_DEATH_FADE = 48; // last frames fade, before blink
#endif

ikari::ikari()
  : snkBoard(ym, fm, CHIPS, ROM_END, ROM_END, {A_IDLE_PC, RAM_E000 + A_IDLE_FLAG - RAM_START, A_IDLE_BUSY, WAKE_IRQ},
             {B_IDLE_PC, RAM_E000 + B_IDLE_FLAG - RAM_START, B_IDLE_BUSY, WAKE_IRQ},
             {SOUND_IDLE_PC, SOUND_RAM + SOUND_IDLE_FLAG - SOUND_RAM_START, SOUND_IDLE_BUSY, 0, SOUND_IDLE_PASS,
              {NO_IDLE, NO_IDLE}},
             ROM_END),
    ikari_rom_a(ikari_rom_a_blob),
    ikari_rom_b(ikari_rom_b_blob),
    ikari_rom_snd(ikari_rom_snd_blob),
    ikari_chars(ikari_chars_blob),
    ikari_palette(ikari_palette_blob),
    ikari_bg_shadow(ikari_bg_shadow_blob),
    ikari_bg(ikari_bg_blob),
    ikari_sp16(ikari_sp16_blob),
    ikari_sp32(ikari_sp32_blob) {
  rom_a = ikari_rom_a.data();
  rom_b = ikari_rom_b.data();
  rom_snd = ikari_rom_snd.data();
  chars = ikari_chars.data();
  palette = ikari_palette.data();
  bg_shadow = ikari_bg_shadow.data();
  bg_tiles = ikari_bg.data();
  sp16_gfx = ikari_sp16.data();
  sp32_gfx = ikari_sp32.data();

  markBlankChars(ikari_chars.size());
}

void ikari::reset() {
  machineBase::reset();
  bg_x = bg_y = 0;
  sp16_x = sp16_y = 0;
  sp32_x = sp32_y = 0;
  hf_x = hf_y = 0;
  tx_bank = 0;
  resetBoard();
}

// MAME hardflags_check: 1 unless sprite n is more than 0x20 away from
// (x0, y0) on both axes, 9 bit wrap
uint8_t ikari::hardflagsCheck(const uint8_t *sr, uint16_t x0, uint16_t y0, uint8_t n) {
  const uint8_t *e = sr + 4 * n;
  const uint16_t x = e[2] | ((e[3] & HF_SPRITE_MSB_X) << 1);
  const uint16_t y = e[0] | ((e[3] & HF_SPRITE_MSB_Y) << 4);
  const uint16_t dx = (x - x0) & HF_WRAP;
  const uint16_t dy = (y - y0) & HF_WRAP;
  const bool far_x = dx > HF_NEAR && dx <= HF_WRAP + 1 - HF_NEAR;
  const bool far_y = dy > HF_NEAR && dy <= HF_WRAP + 1 - HF_NEAR;
  return far_x && far_y ? 0 : 1;
}

uint8_t ikari::hardflags8(uint8_t first) const {
  const uint8_t *sr = memory + RAM_E000 + HF_SPRITES;
  uint8_t v = 0;
  for (uint8_t i = 0; i < 8; i++) {
    v |= hardflagsCheck(sr, hf_x, hf_y, first + i) << i;
  }
  return v;
}

// boot test reads bits 0-1, the game bits 4-5
uint8_t ikari::hardflags7() const {
  const uint8_t *sr = memory + RAM_E000 + HF_SPRITES;
  const uint8_t a = hardflagsCheck(sr, hf_x, hf_y, HF7_FIRST);
  const uint8_t b = hardflagsCheck(sr, hf_x, hf_y, HF7_FIRST + 1);
  return a | (b << 1) | (a << 4) | (b << 5);
}

// CPU A and B: own ROM, the shared bg RAM (with its mirror) and RAM through
// the maps; sound CPU: ROM and RAM. Ports are left for ioRead / ioWrite.
void ikari::start() {
  for (uint8_t c = CPU_A; c < MAIN_CPUS; c++) {
    Z80Map &map = maps[c];
    map.mapRead(0x0000, ROM_END - 1, c == CPU_A ? rom_a : rom_b);
    for (uint32_t a = BG_START; a < RAM_START; a += BG_MASK + 1) {
      map.mapRead(a, a + BG_MASK, memory + BG_RAM);
      map.mapWrite(a, a + BG_MASK, memory + BG_RAM);
    }
    map.mapRead(RAM_START, 0xffff, memory + RAM_E000);
    map.mapWrite(RAM_START, 0xffff, memory + RAM_E000);
  }

  Z80Map &sound = maps[CPU_SOUND];
  sound.mapRead(0x0000, ROM_END - 1, rom_snd);
  sound.mapRead(SOUND_RAM_START, SOUND_RAM_END - 1, memory + SOUND_RAM);
  sound.mapWrite(SOUND_RAM_START, SOUND_RAM_END - 1, memory + SOUND_RAM);

  selectCpu(CPU_A, maps[CPU_A]);
}

unsigned char ikari::ioRead(unsigned short Addr) {
  if (current_cpu == CPU_SOUND) {
    return rdSound(Addr);
  }
  return current_cpu == CPU_A ? rdA(Addr) : rdB(Addr);
}

void ikari::ioWrite(unsigned short Addr, unsigned char Value) {
  if (current_cpu == CPU_SOUND) {
    wrSound(Addr, Value);
    return;
  }
  if (Addr < ROM_END) {
    return;
  }
  if (current_cpu == CPU_A) {
    wrA(Addr, Value);
  } else {
    wrB(Addr, Value);
  }
}

// $C000-$CFFF ports both CPUs see: hardflags
uint8_t ikari::rdCommon(uint16_t Addr) {
  switch (Addr) {
    case 0xce00:
    case 0xce20:
    case 0xce40:
    case 0xce60:
    case 0xce80:
    case 0xcea0:
      return hardflags8(((Addr - 0xce00) >> 5) * 8);
    case 0xcee0:
      return hardflags7();
  }
  return IN_IDLE;
}

uint8_t ikari::rdA(uint16_t Addr) {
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
      return IKARI_DIP_1;
    case 0xc600:
      return IKARI_DIP_2 |
             (input->demoSoundsOff() ? IKARI_DIP_DEMO_SOUNDS_OFF : IKARI_DIP_DEMO_SOUNDS_ON);
    case 0xc700:
      assertNmi(CPU_B);
      return IN_IDLE;
  }
  return rdCommon(Addr);
}

uint8_t ikari::rdB(uint16_t Addr) {
  if (Addr == 0xc000) {
    assertNmi(CPU_A);
    return IN_IDLE;
  }
  return rdCommon(Addr);
}

// hardflags position, text bank
void ikari::wrCommon(uint16_t Addr, uint8_t Value) {
  switch (Addr) {
    case 0xc980:
      tx_bank = Value;
      return;
    case 0xcc00:
      hf_y = (hf_y & 0x100) | Value;
      return;
    case 0xcc80:
      hf_x = (hf_x & 0x100) | Value;
      return;
    case 0xcd80:
      hf_x = (hf_x & 0xff) | ((Value & HF_MSB_X) << 1);
      hf_y = (hf_y & 0xff) | ((Value & HF_MSB_Y) << 2);
      return;
  }
}

void ikari::wrA(uint16_t Addr, uint8_t Value) {
  switch (Addr) {
    case 0xc400:
#ifdef LED_PIN
      if (Value == SFX_BLAST) {
        led_blast = LED_BLAST_FRAMES;
      } else if (Value == SFX_BOOM) {
        led_boom = LED_BOOM_FRAMES;
      }
#endif
      soundCommand(Value);
      return;
    case 0xc700:
      ackNmi(CPU_A);
      return;
    case 0xc800:
      bg_y = (bg_y & 0x100) | Value;
      return;
    case 0xc880:
      bg_x = (bg_x & 0x100) | Value;
      return;
    case 0xc900:
      bg_x = (bg_x & 0xff) | ((Value & 0x02) << 7);
      bg_y = (bg_y & 0xff) | ((Value & 0x01) << 8);
      return;
    case 0xca00:
      sp16_y = (sp16_y & 0x100) | Value;
      return;
    case 0xca80:
      sp16_x = (sp16_x & 0x100) | Value;
      return;
    case 0xcb00:
      sp32_y = (sp32_y & 0x100) | Value;
      return;
    case 0xcb80:
      sp32_x = (sp32_x & 0x100) | Value;
      return;
    case 0xcd00:
      sp32_x = (sp32_x & 0xff) | ((Value & 0x20) << 3);
      sp16_x = (sp16_x & 0xff) | ((Value & 0x10) << 4);
      sp32_y = (sp32_y & 0xff) | ((Value & 0x08) << 5);
      sp16_y = (sp16_y & 0xff) | ((Value & 0x04) << 6);
      return;
  }
  wrCommon(Addr, Value);
}

void ikari::wrB(uint16_t Addr, uint8_t Value) {
  if (Addr == 0xc000) {
    ackNmi(CPU_B);
    return;
  }
  wrCommon(Addr, Value);
}

uint8_t ikari::rdSound(uint16_t Addr) {
  switch (Addr) {
    case 0xe000:
      return sound_latch;
    case 0xe800:
      return ymStatus(0);
    case 0xf000:
      return ymStatus(1);
    case 0xf800:
      return sound_status;
  }
  return IN_IDLE;
}

// $F800: a low bit 4..7 acks YM1 IRQ, YM2 IRQ, busy, command
void ikari::wrSound(uint16_t Addr, uint8_t Value) {
  switch (Addr) {
    case 0xe800:
      ymAddress(0, Value);
      return;
    case 0xec00:
      ymData(0, Value);
      return;
    case 0xf000:
      ymAddress(1, Value);
      return;
    case 0xf400:
      ymData(1, Value);
      return;
    case 0xf800:
      soundClear(~(Value >> SND_ACK_SHIFT) & SND_BITS);
      return;
  }
}

void ikari::run_frame() {
  runSlices(MAIN_CYCLES, SOUND_CYCLES);
}

// the render input as the vblank IRQ sees it
void ikari::latchVideo() {
  vblank.publish([this](VideoState &v) {
    const uint8_t *ram = memory + RAM_E000;
    memcpy(v.sp32, ram, sizeof(v.sp32));
    memcpy(v.sp16, ram + HF_SPRITES, sizeof(v.sp16));
    memcpy(v.bg, memory + BG_RAM, sizeof(v.bg));
    memcpy(v.tx, ram + TX_RAM, sizeof(v.tx));
    // page 2: columns 34, 35 at rows 0, 32; columns 0, 1 at rows 30, 31
    const uint8_t *edge = ram + TX_RAM + TX_PAGE;
    memcpy(v.tx_edge[0], edge + 30 * TX_ROWS, 2 * TX_ROWS);
    memcpy(v.tx_edge[2], edge, 2 * TX_ROWS);
    v.bg_x = bg_x;
    v.bg_y = bg_y;
    v.sp16_x = sp16_x;
    v.sp16_y = sp16_y;
    v.sp32_x = sp32_x;
    v.sp32_y = sp32_y;
    v.tx_bank = tx_bank;
  });
}

// MAME ikari_draw_sprites: entries first..last-1 of a block, culled to the
// visible area
void ikari::addSprites(const uint8_t (*e)[4], uint8_t first, uint8_t last, uint16_t x0,
                       uint16_t y0, uint8_t size) {
  const uint8_t big = size == 32;
  for (uint8_t n = first; n < last; n++) {
    const uint8_t *s = e[n];
    int sx = (x0 + 300 - size - s[2] + ((s[3] & 0x80) << 1)) & 0x1ff;
    int sy = (-y0 + 7 - size + s[0] + ((s[3] & 0x10) << 4)) & 0x1ff;
    if (sx > 512 - size) {
      sx -= 512;
    }
    if (sy > 512 - size) {
      sy -= 512;
    }
    if (sx + size <= 0 || sx >= NATIVE_W || sy + size <= VISIBLE_Y0 || sy >= VISIBLE_Y0 + WIDTH) {
      continue;
    }

    SpriteDraw &d = spr_list[spr_count++];
    d.sx = sx;
    d.sy = sy;
    d.gfx = big ? sp32_gfx[s[1] | ((s[3] & 0x40) << 2)] : sp16_gfx[s[1] | ((s[3] & 0x60) << 3)];
    d.color = (big ? SP32_BASE : SP16_BASE) + 8 * (s[3] & 0x0f);
    d.size = size;
    d.flip_y = false;
  }
}

// order: sp16 0..24, sp32 0..24, sp16 25..49
void ikari::prepare_frame() {
  vblank.read(video);

  spr_count = 0;
  addSprites(video.sp16, 0, SP16_COUNT / 2, video.sp16_x, video.sp16_y, 16);
  addSprites(video.sp32, 0, SP32_COUNT, video.sp32_x, video.sp32_y, 32);
  addSprites(video.sp16, SP16_COUNT / 2, SP16_COUNT, video.sp16_x, video.sp16_y, 16);
}

// bg pen at native column x, panel column u: a tile line holds 16 pens
// along native y in 2 words, pen 0 in the low nibble
__attribute__((always_inline)) inline const uint32_t *ikari::bgTile(int x, int ty,
                                                                    uint8_t *color) const {
  const uint16_t tx = (x + video.bg_x - BG_DX) & BG_WRAP;
  const uint8_t *map = video.bg + 2 * BG_ROWS * (tx >> 4);
  const int trow = (ty >> 4) & (BG_ROWS - 1);
  const uint8_t attr = map[2 * trow + 1];
  const uint16_t code = map[2 * trow] | ((attr & 3) << 8);
  *color = (attr & 0x70) >> 4 << 4;
  return bg_tiles[code] + 2 * (tx & 15);
}

// bg color index (color + pen) under panel column u of native column x
uint8_t GAME_IRAM HAL_HOT_CODE ikari::bgIndex(int x, int u) const {
  const int ty = video.bg_y + u;
  uint8_t color;
  const uint32_t *line = bgTile(x, ty, &color);
  const int i = ty & 15;
  return color + ((line[i >> 3] >> ((i & 7) << 2)) & 15);
}

// 8 pens of a tile word, pen 0 in the low nibble
__attribute__((always_inline)) static inline void blitPens(uint16_t *dst, uint32_t p,
                                                           const unsigned short *colors) {
  dst[0] = colors[p & 15];
  dst[1] = colors[(p >> 4) & 15];
  dst[2] = colors[(p >> 8) & 15];
  dst[3] = colors[(p >> 12) & 15];
  dst[4] = colors[(p >> 16) & 15];
  dst[5] = colors[(p >> 20) & 15];
  dst[6] = colors[(p >> 24) & 15];
  dst[7] = colors[p >> 28];
}

// One panel line = native column x of the 512 x 512 bg plane, walked along
// native y, a word (8 pens) at a time
__attribute__((optimize("O2"))) void GAME_IRAM HAL_HOT_CODE ikari::blitBgLine(uint16_t *dst, int x) {
  int ty = video.bg_y;
  for (int u = 0; u < WIDTH;) {
    uint8_t color;
    const uint32_t *line = bgTile(x, ty, &color);
    const unsigned short *colors = palette + BG_PALETTE + color;

    int i = ty & 15;
    const int to = i + WIDTH - u < 16 ? i + WIDTH - u : 16;
    u += to - i;
    while (i < to) {
      if (!(i & 7) && to - i >= 8) {
        blitPens(dst, line[i >> 3], colors);
        dst += 8;
        i += 8;
        continue;
      }
      const int end = (i | 7) + 1 < to ? (i | 7) + 1 : to;
      uint32_t p = line[i >> 3] >> ((i & 7) << 2);
      for (; i < end; i++, p >>= 4) {
        *dst++ = colors[p & 15];
      }
    }
    ty = (ty | 15) + 1;
  }
}

// layers bottom to top: bg, sprites, text; main.cpp zeroes the margins
void GAME_IRAM HAL_HOT_CODE ikari::render_row(short row) {
  const int x_top = NATIVE_W - 1 - 8 * row; // native x of strip line 0
  for (int l = 0; l < 8; l++) {
    uint16_t *dst = stripLine(l);
    blitBgLine(dst, x_top - l);
  }
  blitSprites(x_top, 0, spr_count);
  blitText(x_top, video.tx, video.tx_edge, (video.tx_bank & TX_BANK_CHARS) ? TX_BANK_SIZE : 0,
           TX_PALETTE + ((video.tx_bank & TX_BANK_PALETTE) << 4), TX_COLOR_FIXED);
}

#ifdef LED_PIN
// game colors: Ralf's red, olive drab, jungle green, Clark's blue, blasts
static constexpr CRGB IKARI_LED_RED = CRGB(0xd00808);
static constexpr CRGB IKARI_LED_OLIVE = CRGB(0x585808);
static constexpr CRGB IKARI_LED_JUNGLE = CRGB(0x10a018);
static constexpr CRGB IKARI_LED_BLUE = CRGB(0x1030d0);
static constexpr CRGB IKARI_LED_MUZZLE = CRGB(0xffc020);
static constexpr CRGB IKARI_LED_BLAST = CRGB(0xff5000);
static const int LED_CENTER = NUM_LEDS / 2;

// red player left, jungle in the middle, blue player right
const CRGB ikari::MENU_LEDS[NUM_LEDS] = {IKARI_LED_RED,    IKARI_LED_OLIVE, IKARI_LED_JUNGLE, IKARI_LED_JUNGLE,
                                         IKARI_LED_JUNGLE, IKARI_LED_OLIVE, IKARI_LED_BLUE};

// player died: red blinks, then fades out
static void deathLeds(CRGB *leds, uint8_t left) {
  CRGB c = IKARI_LED_RED;
  if (left >= LED_DEATH_FADE) {
    c = (left & 8) ? c : CRGB(CRGB::Black);
  } else {
    c.nscale8(left * 5);
  }
  fill_solid(leds, NUM_LEDS, c);
}

// big explosion: yellow flash cooling to red, flickering
static void boomLeds(CRGB *leds, uint8_t left, uint8_t frame) {
  CRGB c = IKARI_LED_MUZZLE;
  nblend(c, IKARI_LED_RED, (LED_BOOM_FRAMES - left) * 10);
  c.nscale8(left * 10 + 15);
  if (frame & 1) {
    c.nscale8(160);
  }
  fill_solid(leds, NUM_LEDS, c);
}

// grenade blast: orange ring growing from the center, fading
static void blastLeds(CRGB *leds, uint8_t left) {
  const int radius = (LED_BLAST_FRAMES - left) / 3;
  for (int i = 0; i < NUM_LEDS; i++) {
    if (abs(i - LED_CENTER) <= radius) {
      nblend(leds[i], IKARI_LED_BLAST, left * 14);
    }
  }
}

// menu colors with breathing jungle, muzzle flicker while FIRE is held,
// blasts and explosions from the sound commands, death from game RAM
void ikari::gameLeds(CRGB *leds) {
  led_frame++;

  // the boot RAM test sets the flag too
  const bool dying = game_started && (memory[RAM_E000 + P1_STATE] & P1_DYING);
  if (dying && !led_dying) {
    led_death = LED_DEATH_FRAMES;
  }
  led_dying = dying;
  if (led_death) {
    led_blast = led_boom = 0; // no stale blast after the death
    deathLeds(leds, --led_death);
    return;
  }

  if (led_boom) {
    boomLeds(leds, --led_boom, led_frame);
    return;
  }

  // jungle breathes, period 128 frames
  ledShow(leds, MENU_LEDS);
  const uint8_t t = led_frame & 0x7f;
  const uint8_t level = 128 + 2 * (t < 64 ? t : 127 - t);
  for (int i = 1; i < NUM_LEDS - 1; i++) {
    leds[i].nscale8(level);
  }

  if ((input->buttons_get() & BUTTON_FIRE) && (led_frame & 2)) {
    leds[LED_CENTER] = IKARI_LED_MUZZLE;
  }

  if (led_blast) {
    blastLeds(leds, --led_blast);
  }
}
#endif

#endif // GAME_IKARI
