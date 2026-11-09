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

// Wait loops for the vblank IRQ handler (A 68 %, B 90 % of their fetches
// in attract); no cycle timers on A and B: their slice ends.
//   A $0097: bit 7,(hl) / jr nz,$0097              hl = $FC58
//   B $0098: ei / ld hl,$FE40 / bit 0,(hl) / jr nz,$0098
// The sound CPU has no wait loop: it runs its multiply routine at $01FA.
static const uint16_t A_IDLE_PC = 0x0097;
static const uint16_t A_IDLE_FLAG = 0xfc58;
static const uint8_t A_IDLE_BUSY = 0x80;
static const uint16_t B_IDLE_PC = 0x0098;
static const uint16_t B_IDLE_FLAG = 0xfe40; // text RAM
static const uint8_t B_IDLE_BUSY = 0x01;

tnk3::tnk3()
  : snkBoard(ym, fm, CHIPS, {A_IDLE_PC, uint16_t(A_IDLE_FLAG - A_RAM_START), A_IDLE_BUSY},
             {B_IDLE_PC, uint16_t(TX_RAM + B_IDLE_FLAG - TX_START), B_IDLE_BUSY},
             {NO_IDLE, 0, 1}, SOUND_ROM_END),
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

void tnk3::run_frame() {
  runSlices(MAIN_CYCLES, SOUND_CYCLES);
}

void tnk3::latchVideo() {}

void tnk3::prepare_frame() {}

uint8_t tnk3::bgIndex(int x, int u) const {
  return 0;
}

void tnk3::render_row(short row) {}

#ifdef LED_PIN
void tnk3::menuLeds(CRGB *leds) {
  fill_solid(leds, NUM_LEDS, CRGB(CRGB::Black));
}

void tnk3::gameLeds(CRGB *leds) {
  menuLeds(leds);
}
#endif

#endif // GAME_TNK3
