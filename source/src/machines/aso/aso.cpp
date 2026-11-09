#include "../../catalog.h"
#ifdef GAME_ASO

#include "aso.h"
#include "aso_rom_a.h"
#include "aso_rom_b.h"
#include "aso_rom_snd.h"
#include "aso_chars.h"
#include "aso_bg.h"
#include "aso_sp16.h"
#include "aso_cmap.h"
#include "aso_dipswitches.h"

// CPU A and B: 13.4 MHz / 4, sound Z80 8 MHz / 2 per 60 Hz frame
static const int32_t MAIN_CYCLES = 3350000 / 60;
static const int32_t SOUND_CYCLES = 4000000 / 60;

static const uint16_t ROM_END = 0xc000; // CPU A, B: ROM at 0000-bfff

// CPU A: $D800-$FFFF is memory[] 0..$27FF (shared, sprites, bg, text)
static const uint16_t A_RAM_START = 0xd800;
// CPU B: $C800-$E7FF is memory[] 0..$1FFF, text at $F800
static const uint16_t B_RAM_START = 0xc800;
static const uint16_t B_RAM_END = 0xe800;
static const uint16_t TX_START = 0xf800;
static const uint16_t B_NMI = 0xc000;

// sound CPU (MAME aso_YM3526_sound_map)
static const uint16_t SOUND_ROM_END = 0xc000;
static const uint16_t SOUND_RAM_START = 0xc000;
static const uint16_t SOUND_RAM_END = 0xc800;

// IN1, active low (MAME INPUT_PORTS aso)
static const uint8_t STICK_UP = 0x01;
static const uint8_t STICK_DOWN = 0x02;
static const uint8_t STICK_LEFT = 0x04;
static const uint8_t STICK_RIGHT = 0x08;
static const uint8_t IN1_BUTTON3 = 0x10; // armor
static const uint8_t IN1_BUTTON1 = 0x20; // air shot
static const uint8_t IN1_BUTTON2 = 0x40; // ground missile

// $C800 video attributes: scroll bit 8 of bg and sprites (b5 flip: unused,
// no flip DIP)
static const uint8_t ATTR_BG_Y8 = 0x10;
static const uint8_t ATTR_SP_Y8 = 0x08;
static const uint8_t ATTR_BG_X8 = 0x02;
static const uint8_t ATTR_SP_X8 = 0x01;

// video (MAME snk_v.cpp aso = jcross + scrolldx 15 + 256): bg 64x64 tiles
// of 8x8, SCAN_COLS, one byte each, code + bank (cf00 b5-4 << 8), color
// for the whole layer (cf00 b3-0 ^ 8); scrolldy 8 against the visible area
static const int BG_DX = 15 + 256;
static const uint16_t BG_WRAP = 0x1ff;
static const uint16_t BG_PALETTE = 0x080;
static const uint16_t TX_PALETTE = 0x180;
static const uint16_t TX_EDGE = 0x400; // text RAM page 2
// sprites (tnk3_draw_sprites with 1024 codes): 16 x 16, 8 pens per color
// from 0x000, no flip
static const int SPR_SIZE = 16;
static const int SPR_DX = 301;
static const int SPR_DY = 7;
static const uint8_t SPR_X8 = 0x80;     // attr: x bit 8
static const uint8_t SPR_Y8 = 0x10;     // y bit 8
static const uint8_t SPR_BANK9 = 0x20;  // code bit 9
static const uint8_t SPR_BANK8 = 0x40;  // code bit 8

#ifdef LED_PIN
// sound command of CPU A (with 0xa7) as an enemy explodes (attract demo)
static const uint8_t SFX_EXPLOSION = 0x95;
static const uint8_t LED_FLASH_FRAMES = 12;
#endif

// Wait loops for an IRQ handler (A 15 %, B 25 %, sound 44 % of their
// fetches in attract): the handler clears the flag bit the loop polls.
//   A $009F: bit 7,(hl) / jp nz,$009F           hl = $E776
//   B $008A: bit 1,(hl) / jp nz,$008A           hl = $FC40 (text RAM)
//   S $00A7: bit 7,(hl) / jp nz,$00A7           hl = $C098, 12 + 10 cycles
// B's IRQ handler returns without EI: B polls with interrupts off until
// CPU A clears the flag (A $00DC: res 1,($FC40)). A and B have no cycle
// timers: their slice ends. The sound pass is charged in cycles (the YM
// timers run on them).
static const uint16_t A_IDLE_PC = 0x009f;
static const uint16_t A_IDLE_FLAG = 0xe776;
static const uint8_t A_IDLE_BUSY = 0x80;
static const uint16_t B_IDLE_PC = 0x008a;
static const uint16_t B_IDLE_FLAG = 0xfc40;
static const uint8_t B_IDLE_BUSY = 0x02;
static const uint16_t SOUND_IDLE_PC = 0x00a7;
static const uint16_t SOUND_IDLE_FLAG = 0xc098;
static const uint8_t SOUND_IDLE_BUSY = 0x80;
static const uint32_t SOUND_IDLE_PASS = 22;

aso::aso()
  : snkBoard(ym, fm, CHIPS, ROM_END, ROM_END, {A_IDLE_PC, uint16_t(A_IDLE_FLAG - A_RAM_START), A_IDLE_BUSY, WAKE_IRQ},
             {B_IDLE_PC, uint16_t(TX_RAM + B_IDLE_FLAG - TX_START), B_IDLE_BUSY, WAKE_WRITE},
             {SOUND_IDLE_PC, uint16_t(SOUND_RAM + SOUND_IDLE_FLAG - SOUND_RAM_START), SOUND_IDLE_BUSY,
              SOUND_IDLE_BUSY, SOUND_IDLE_PASS, {NO_IDLE, NO_IDLE}},
             SOUND_ROM_END),
    aso_rom_a(aso_rom_a_blob),
    aso_rom_b(aso_rom_b_blob),
    aso_rom_snd(aso_rom_snd_blob),
    aso_chars(aso_chars_blob),
    aso_bg(aso_bg_blob),
    aso_palette(aso_palette_blob),
    aso_sprite_shadow(aso_sprite_shadow_blob),
    aso_bg_shadow(aso_bg_shadow_blob),
    aso_sp16(aso_sp16_blob) {
  rom_a = aso_rom_a.data();
  rom_b = aso_rom_b.data();
  rom_snd = aso_rom_snd.data();
  chars = aso_chars.data();
  bg_tiles = aso_bg.data();
  sp16_gfx = aso_sp16.data();
  palette = aso_palette.data();
  bg_shadow = aso_bg_shadow.data();
  sprite_shadow = aso_sprite_shadow.data();
  markBlankChars(aso_chars.size());
}

void aso::reset() {
  machineBase::reset();
  bg_x = bg_y = 0;
  sp_x = sp_y = 0;
  bg_bank = 0;
  resetBoard();
}

// FIRE: air shot and ground missile together; controller L1 / B fire one
// of them; the action key (and R1): button 3, armor
uint8_t aso::readControls(unsigned keys) {
  uint8_t v = IN_IDLE;
  if (keys & BUTTON_UP) {
    v &= ~STICK_UP;
  }
  if (keys & BUTTON_DOWN) {
    v &= ~STICK_DOWN;
  }
  if (keys & BUTTON_LEFT) {
    v &= ~STICK_LEFT;
  }
  if (keys & BUTTON_RIGHT) {
    v &= ~STICK_RIGHT;
  }

  if (keys & (BUTTON_FIRE | BUTTON_L1)) {
    v &= ~IN1_BUTTON1;
  }
  if (keys & (BUTTON_FIRE | BUTTON_B)) {
    v &= ~IN1_BUTTON2;
  }
  if (keys & (ACTION_KEY | BUTTON_R1)) {
    v &= ~IN1_BUTTON3;
  }
  return v;
}

// CPU A: ROM and $D800-$FFFF; CPU B: ROM, $C800-$E7FF and the text RAM;
// sound CPU: ROM and RAM. Ports are left for ioRead / ioWrite.
void aso::start() {
  Z80Map &a = maps[CPU_A];
  a.mapRead(0x0000, ROM_END - 1, rom_a);
  a.mapRead(A_RAM_START, 0xffff, memory);
  a.mapWrite(A_RAM_START, 0xffff, memory);

  Z80Map &b = maps[CPU_B];
  b.mapRead(0x0000, ROM_END - 1, rom_b);
  b.mapRead(B_RAM_START, B_RAM_END - 1, memory);
  b.mapWrite(B_RAM_START, B_RAM_END - 1, memory);
  b.mapRead(TX_START, 0xffff, memory + TX_RAM);
  b.mapWrite(TX_START, 0xffff, memory + TX_RAM);

  Z80Map &sound = maps[CPU_SOUND];
  sound.mapRead(0x0000, SOUND_ROM_END - 1, rom_snd);
  sound.mapRead(SOUND_RAM_START, SOUND_RAM_END - 1, memory + SOUND_RAM);
  sound.mapWrite(SOUND_RAM_START, SOUND_RAM_END - 1, memory + SOUND_RAM);

  selectCpu(CPU_A, maps[CPU_A]);
}

unsigned char aso::ioRead(unsigned short Addr) {
  if (current_cpu == CPU_SOUND) {
    return rdSound(Addr);
  }
  if (current_cpu == CPU_A) {
    return rdA(Addr);
  }

  // CPU B
  if (Addr == B_NMI) {
    assertNmi(CPU_A);
  }
  return IN_IDLE;
}

void aso::ioWrite(unsigned short Addr, unsigned char Value) {
  if (current_cpu == CPU_SOUND) {
    wrSound(Addr, Value);
    return;
  }
  if (Addr < ROM_END) {
    return;
  }
  if (current_cpu == CPU_A) {
    wrA(Addr, Value);
    return;
  }

  // CPU B
  if (Addr == B_NMI) {
    ackNmi(CPU_B);
  }
}

// CPU A $C000-$CFFF: ports
uint8_t aso::rdA(uint16_t Addr) {
  switch (Addr) {
    case 0xc000:
      return readIn0();
    case 0xc100:
      return readControls(input->buttons_get());
    case 0xc500:
      return ASO_DIP_1;
    case 0xc600:
      return ASO_DIP_2 | (input->demoSoundsOff() ? ASO_DIP_DEMO_SOUNDS_OFF : ASO_DIP_DEMO_SOUNDS_ON);
    case 0xc700:
      assertNmi(CPU_B);
      return IN_IDLE;
  }
  return IN_IDLE; // c200: player 2, idle
}

void aso::wrA(uint16_t Addr, uint8_t Value) {
  switch (Addr) {
    case 0xc400:
#ifdef LED_PIN
      if (Value == SFX_EXPLOSION) {
        led_flash = LED_FLASH_FRAMES;
      }
#endif
      soundCommand(Value);
      return;
    case 0xc700:
      ackNmi(CPU_A);
      return;
    case 0xc800:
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
    case 0xcf00:
      bg_bank = Value;
      return;
  }
}

// MAME aso: e000 clears busy and the latch, f004 acks the command IRQ,
// f006 the YM IRQ
uint8_t aso::rdSound(uint16_t Addr) {
  switch (Addr) {
    case 0xd000:
      return sound_latch;
    case 0xe000:
      sound_latch = 0;
      soundClear(SND_BUSY);
      return IN_IDLE;
    case 0xf000:
      return ymStatus(0);
    case 0xf004:
      soundClear(SND_CMD);
      return IN_IDLE;
    case 0xf006:
      soundClear(SND_YM1);
      return IN_IDLE;
  }
  return IN_IDLE;
}

void aso::wrSound(uint16_t Addr, uint8_t Value) {
  switch (Addr) {
    case 0xf000:
      ymAddress(0, Value);
      return;
    case 0xf001:
      ymData(0, Value);
      return;
  }
}

void aso::run_frame() {
  runSlices(MAIN_CYCLES, SOUND_CYCLES);
}

// the render input as the vblank IRQ sees it: only the visible bg window
void aso::latchVideo() {
  vblank.publish([this](VideoState &v) {
    memcpy(v.spr, memory + SPR_RAM, sizeof(v.spr));

    const uint8_t col0 = ((bg_x - BG_DX) & BG_WRAP) >> 3;
    const uint8_t row0 = (bg_y & BG_WRAP) >> 3;
    for (uint8_t c = 0; c < BG_WIN_COLS; c++) {
      const uint8_t *col = memory + BG_RAM + BG_TILES * ((col0 + c) & (BG_TILES - 1));
      const uint8_t first = BG_TILES - row0 < BG_WIN_ROWS ? BG_TILES - row0 : BG_WIN_ROWS;
      memcpy(v.bg[c], col + row0, first);
      memcpy(v.bg[c] + first, col, BG_WIN_ROWS - first);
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
    v.bg_bank = bg_bank;
  });
}

// MAME tnk3_draw_sprites order (later on top), culled to the visible area
void aso::prepare_frame() {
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
    d.gfx = sp16_gfx[s[1] | ((s[3] & SPR_BANK8) << 2) | ((s[3] & SPR_BANK9) << 4)];
    d.color = 8 * (s[3] & 0x0f);
    d.size = SPR_SIZE;
    d.flip_y = false;
  }
}

// bg map byte under native column x at bg plane row ty
__attribute__((always_inline)) inline uint8_t aso::bgCell(int x, int ty) const {
  const uint16_t tx = (x + video.bg_x - BG_DX) & BG_WRAP;
  const uint8_t c = ((tx >> 3) - video.bg_col0) & (BG_TILES - 1);
  const uint8_t r = (((ty & BG_WRAP) >> 3) - video.bg_row0) & (BG_TILES - 1);
  return video.bg[c][r];
}

// bg tile code bits 9-8 and the layer's palette offset (MAME aso_bg_bank_w)
static inline uint16_t bgTileBank(uint8_t bank) {
  return (bank & 0x30) << 4;
}

static inline uint8_t bgColor(uint8_t bank) {
  return ((bank & 0x0f) ^ 8) << 4;
}

// bg color index (color + pen, 0..255) under panel column u of native column x
uint8_t SNK_RENDER_HOT aso::bgIndex(int x, int u) const {
  const int ty = video.bg_y + u;
  const uint16_t code = bgCell(x, ty) + bgTileBank(video.bg_bank);
  const uint32_t line = bg_tiles[code][(x + video.bg_x - BG_DX) & 7];
  return bgColor(video.bg_bank) + ((line >> ((ty & 7) << 2)) & 15);
}

// One panel line = native column x of the 512 x 512 bg plane, walked along
// native y a tile (one word of 8 pens) at a time
__attribute__((optimize("O2"))) void SNK_RENDER_HOT aso::blitBgLine(uint16_t *dst, int x) {
  const int px = (x + video.bg_x - BG_DX) & 7;
  const uint16_t bank = bgTileBank(video.bg_bank);
  const unsigned short *colors = palette + BG_PALETTE + bgColor(video.bg_bank);
  int ty = video.bg_y;
  for (int u = 0; u < WIDTH;) {
    const uint16_t code = bgCell(x, ty) + bank;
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
void SNK_RENDER_HOT aso::render_row(short row) {
  const int x_top = NATIVE_W - 1 - 8 * row; // native x of strip line 0
  for (int l = 0; l < 8; l++) {
    blitBgLine(stripLine(l), x_top - l);
  }
  blitSprites(x_top, 0, spr_count);
  blitText(x_top, video.tx, video.tx_edge, 0, TX_PALETTE, TX_COLOR_FROM_CODE);
}

#ifdef LED_PIN
// logo colors: blue shadow, purple letters and their highlight, gold "S"
static constexpr CRGB ASO_LED_BLUE = CRGB(0x00439d);
static constexpr CRGB ASO_LED_PURPLE = CRGB(0x8f628f);
static constexpr CRGB ASO_LED_LIGHT = CRGB(0xae8fae);
static constexpr CRGB ASO_LED_GOLD = CRGB(0xe0a123);
static const int LED_CENTER = NUM_LEDS / 2;

// blue at the ends, gold in the middle
const CRGB aso::MENU_LEDS[NUM_LEDS] = {ASO_LED_BLUE, ASO_LED_PURPLE, ASO_LED_LIGHT, ASO_LED_GOLD,
                                      ASO_LED_LIGHT, ASO_LED_PURPLE, ASO_LED_BLUE};

// menu colors; an explosion flashes gold out from the center
void aso::gameLeds(CRGB *leds) {
  ledShow(leds, MENU_LEDS);
  if (!led_flash) {
    return;
  }
  const uint8_t left = --led_flash;
  const int radius = (LED_FLASH_FRAMES - left) / 3;
  for (int i = 0; i < NUM_LEDS; i++) {
    if (abs(i - LED_CENTER) <= radius) {
      nblend(leds[i], ASO_LED_GOLD, left * 20);
    }
  }
}
#endif

#endif // GAME_ASO
