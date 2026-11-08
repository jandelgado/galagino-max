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

// Z80 opcode cycle table (static in Tables.h). A host test including
// Z80.c already has it.
#ifndef IKARI_Z80_TABLES_INCLUDED
#include "../../cpus/z80/Tables.h"
#endif

// action key: START with a COIN pin or the galagino controller, else EXTRA
// (without a COIN pin BUTTON_START only follows a virtual coin, 600 ms late)
#ifdef INPUT_START_BUTTON
static const unsigned int ACTION_KEY = BUTTON_START;
#else
static const unsigned int ACTION_KEY = BUTTON_EXTRA;
#endif

static const uint16_t ROM_END = 0xc000;
static const uint16_t BG_START = 0xd000;
static const uint16_t BG_MASK = 0x07ff; // $D000-$D7FF, mirror $D800
static const uint16_t RAM_START = 0xe000;

// CPU A and B: 13.4 MHz / 4 per 60 Hz frame, interleaved in slices
// (MAME runs them in 1/6000 s quanta, 100 per frame)
static const int32_t MAIN_CYCLES = 3350000 / 60;
static const uint8_t SLICES = 16;
static const int MIN_STEP_CYCLES = 4;
static const uint8_t OP_EI = 0xfb;

// hardflags: sprites 0..49 of the sp16 block at $E800, 4 bytes each
static const uint16_t HF_SPRITES = 0x0800;
static const uint16_t HF_NEAR = 0x20;
static const uint16_t HF_WRAP = 0x1ff;
static const uint8_t HF_SPRITE_MSB_X = 0x80; // sprite byte 3: x bit 8
static const uint8_t HF_SPRITE_MSB_Y = 0x10; // y bit 8
static const uint8_t HF_MSB_X = 0x80;        // $CD80
static const uint8_t HF_MSB_Y = 0x40;
static const uint8_t HF7_FIRST = 6 * 8;

// IN0 (ikaria layout), active low but busy
static const uint8_t IN0_COIN1 = 0x01;
static const uint8_t IN0_START1 = 0x08;
static const uint8_t IN0_BUSY = 0x20; // active high
static const uint8_t IN_IDLE = 0xff;

// IN1/IN2: idle 0x0f; a direction flips its stick bit and a rotary bit
static const uint8_t IN1_IDLE = 0x0f;
static const uint8_t IN1_UP = 0x21;
static const uint8_t IN1_DOWN = 0x42;
static const uint8_t IN1_LEFT = 0x84;
static const uint8_t IN1_RIGHT = 0x18;

// IN3, active low
static const uint8_t IN3_FIRE = 0x01;
static const uint8_t IN3_GRENADE = 0x02;

// sound_status bits (MAME snk.cpp sndirq_update_callback)
static const uint8_t SND_BUSY = 0x04;
static const uint8_t SND_CMD = 0x08;

ikari::ikari()
  : ikari_rom_a(ikari_rom_a_blob),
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
}

void ikari::reset() {
  machineBase::reset();
  bg_x = bg_y = 0;
  sp16_x = sp16_y = 0;
  sp32_x = sp32_y = 0;
  hf_x = hf_y = 0;
  for (uint8_t c = 0; c < MAIN_CPUS; c++) {
    nmi_line[c] = false;
    nmi_pending[c] = false;
    irq_pending[c] = false;
  }
  sound_latch = 0;
  sound_status = 0;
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

uint8_t ikari::readIn1(unsigned keys) {
  uint8_t v = IN1_IDLE;
  if (keys & BUTTON_UP) {
    v ^= IN1_UP;
  }
  if (keys & BUTTON_DOWN) {
    v ^= IN1_DOWN;
  }
  if (keys & BUTTON_LEFT) {
    v ^= IN1_LEFT;
  }
  if (keys & BUTTON_RIGHT) {
    v ^= IN1_RIGHT;
  }
  return v;
}

unsigned char HAL_HOT_CODE ikari::opZ80(unsigned short Addr) {
  return rdZ80(Addr);
}

unsigned char HAL_HOT_CODE ikari::rdZ80(unsigned short Addr) {
  if (Addr < ROM_END) {
    return (current_cpu == CPU_A ? rom_a : rom_b)[Addr];
  }
  if (Addr >= RAM_START) {
    return memory[RAM_E000 + Addr - RAM_START];
  }
  if (Addr >= BG_START) {
    return memory[BG_RAM + (Addr & BG_MASK)];
  }
  return current_cpu == CPU_A ? rdA(Addr) : rdB(Addr);
}

void HAL_HOT_CODE ikari::wrZ80(unsigned short Addr, unsigned char Value) {
  if (Addr < ROM_END) {
    return;
  }
  if (Addr >= RAM_START) {
    memory[RAM_E000 + Addr - RAM_START] = Value;
    return;
  }
  if (Addr >= BG_START) {
    memory[BG_RAM + (Addr & BG_MASK)] = Value;
    return;
  }
  if (current_cpu == CPU_A) {
    wrA(Addr, Value);
    return;
  }
  wrB(Addr, Value);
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
  const unsigned int keys = input->buttons_get();
  switch (Addr) {
    case 0xc000: {
      uint8_t v = IN_IDLE & ~IN0_BUSY;
      if (keys & BUTTON_COIN) {
        v &= ~IN0_COIN1;
      }
      if (keys & BUTTON_START) {
        v &= ~IN0_START1;
      }
      if (sound_status & SND_BUSY) {
        v |= IN0_BUSY;
      }
      return v;
    }
    case 0xc100:
      return readIn1(keys);
    case 0xc200:
      return IN1_IDLE;
    case 0xc300: {
      uint8_t v = IN_IDLE;
      if (keys & (BUTTON_FIRE | BUTTON_L1)) {
        v &= ~IN3_FIRE;
      }
      if (keys & (ACTION_KEY | BUTTON_B | BUTTON_R1)) {
        v &= ~IN3_GRENADE;
      }
      return v;
    }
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

// hardflags position; $C980 (video unknown) ignored
void ikari::wrCommon(uint16_t Addr, uint8_t Value) {
  switch (Addr) {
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
      sound_latch = Value;
      sound_status |= SND_CMD | SND_BUSY;
      game_started = 1; // first command comes after the boot test
      return;
    case 0xc700:
      nmi_line[CPU_A] = false;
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
    nmi_line[CPU_B] = false;
    return;
  }
  wrCommon(Addr, Value);
}

// rising edge of the NMI line: taken once until the owner acks
void ikari::assertNmi(uint8_t c) {
  if (!nmi_line[c]) {
    nmi_line[c] = true;
    nmi_pending[c] = true;
  }
}

// One instruction; returns its cycles. ICount starts at minus the opcode's
// cycles, so block opcodes (LDIR) do one pass per step, StepZ80 adds the
// prefixed opcode cycles.
static int stepZ80(Z80 &z) {
  const uint8_t op = OpZ80_INL(z.PC.W);
  z.ICount = -Cycles[op];
  StepZ80(&z);
  if (op == OP_EI) {
    z.ICount = -Cycles[op]; // EI parks ICount at 1 for RunZ80
  }
  const int used = -z.ICount;
  return used > MIN_STEP_CYCLES ? used : MIN_STEP_CYCLES;
}

void ikari::runCpu(uint8_t c, int32_t cycles) {
  current_cpu = c;
  Z80 &z = cpu[c];
  while (cycles > 0) {
    if (nmi_pending[c]) {
      nmi_pending[c] = false;
      IntZ80(&z, INT_NMI);
    }
    // irq0_line_hold: held until the CPU enables interrupts
    if (irq_pending[c] && (z.IFF & IFF_1)) {
      irq_pending[c] = false;
      IntZ80(&z, INT_RST38);
    }
    cycles -= stepZ80(z);
  }
}

void ikari::run_frame() {
  for (uint8_t s = 0; s < SLICES; s++) {
    runCpu(CPU_A, MAIN_CYCLES / SLICES);
    runCpu(CPU_B, MAIN_CYCLES / SLICES);
  }
  current_cpu = CPU_A;
  irq_pending[CPU_A] = true;
  irq_pending[CPU_B] = true;
}

void ikari::prepare_frame() {}

// video comes in its own task
void ikari::render_row(short row) {
  memset(frame_buffer, 0, WIDTH * 8 * sizeof(*frame_buffer));
}

#ifdef LED_PIN
void ikari::menuLeds(CRGB *leds) {
  defaultMenuLeds(leds);
}

void ikari::gameLeds(CRGB *leds) {
  defaultMenuLeds(leds);
}
#endif

#endif // GAME_IKARI
