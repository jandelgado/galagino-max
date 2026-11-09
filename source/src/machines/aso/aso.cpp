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

void aso::latchVideo() {}

void aso::prepare_frame() {}

uint8_t aso::bgIndex(int x, int u) const {
  return 0;
}

void HAL_HOT_CODE aso::render_row(short row) {}

#ifdef LED_PIN
const CRGB aso::MENU_LEDS[NUM_LEDS] = {};

void aso::gameLeds(CRGB *leds) {}
#endif

#endif // GAME_ASO
