#include "../../catalog.h"
#ifdef GAME_GUNSMOKE

#include "gunsmoke.h"
#include "gunsmoke_rom.h"
#include "gunsmoke_sound.h"
#include "gunsmoke_chars.h"
#include "gunsmoke_bg.h"
#include "gunsmoke_sprites.h"
#include "gunsmoke_tilemap.h"
#include "gunsmoke_cmap.h"
#include "gunsmoke_dipswitches.h"

// main Z80 3 MHz: INST_PER_FRAME per quarter frame
static const uint16_t MAIN_STEPS = INST_PER_FRAME;
static const uint16_t ROM_END = 0x8000;
static const uint16_t BANK_END = 0xc000;
static const uint16_t BANK_SIZE = 0x4000;

// sound Z80: 3 MHz, IRQ 4 x per frame (MAME 4 * 60 Hz). The IRQ handler
// returns to an idle loop at SOUND_IDLE_PC; stepping it is wasted.
static const uint16_t SOUND_ROM_END = 0x8000;
static const uint16_t SOUND_IRQS = 4;
static const uint16_t SOUND_STEPS = 12500 / 4; // 3 MHz / 240 Hz, >= 4 cycles each
static const uint16_t SOUND_IDLE_PC = 0xffff;

// $C804
static const uint8_t C804_BANK_SHIFT = 2;
static const uint8_t C804_BANK_MASK = 3;
static const uint8_t C804_CHARS = 0x80;

// $C000 SYSTEM, $C001 P1 (active low)
static const uint8_t SYS_START1 = 0x01;
static const uint8_t SYS_COIN1 = 0x40;
static const uint8_t P1_RIGHT = 0x01;
static const uint8_t P1_LEFT = 0x02;
static const uint8_t P1_DOWN = 0x04;
static const uint8_t P1_UP = 0x08;
static const uint8_t P1_FIRE_LEFT = 0x10;
static const uint8_t P1_FIRE_FORWARD = 0x20;
static const uint8_t P1_FIRE_RIGHT = 0x40;
static const uint8_t PORT_IDLE = 0xff;

// $C4C9-$C4CB: the game jumps through this table at the end of level 3
static const uint16_t PROTECTION_FIRST = 0xc4c9;
static const uint8_t PROTECTION[] = {0xff, 0x00, 0x00};

gunsmoke::gunsmoke()
  : gunsmoke_tilemap(gunsmoke_tilemap_blob),
    gunsmoke_chars(gunsmoke_chars_blob),
    gunsmoke_cmap_chars(gunsmoke_cmap_chars_blob),
    gunsmoke_cmap_bg(gunsmoke_cmap_bg_blob),
    gunsmoke_cmap_sprites(gunsmoke_cmap_sprites_blob),
    gunsmoke_pen_masks(gunsmoke_pen_masks_blob),
    gunsmoke_rom_fixed(gunsmoke_rom_fixed_blob),
    gunsmoke_rom_p01(gunsmoke_rom_p01_blob),
    gunsmoke_rom_p23(gunsmoke_rom_p23_blob),
    gunsmoke_sound(gunsmoke_sound_blob),
    gunsmoke_bg(gunsmoke_bg_blob),
    gunsmoke_sprites(gunsmoke_sprites_blob) {
  tilemap = gunsmoke_tilemap.data();
  chars = gunsmoke_chars.data();
  cmap_chars = gunsmoke_cmap_chars.data();
  cmap_bg = gunsmoke_cmap_bg.data();
  cmap_sprites = gunsmoke_cmap_sprites.data();
  char_clear = gunsmoke_pen_masks.data();
  rom_fixed = gunsmoke_rom_fixed.data();
  const uint8_t *p01 = gunsmoke_rom_p01.data(), *p23 = gunsmoke_rom_p23.data();
  for (uint8_t b = 0; b < ROM_PAGES; b++) {
    rom_page[b] = (b < ROM_PAGES / 2 ? p01 : p23) + (b % (ROM_PAGES / 2)) * BANK_SIZE;
  }
  sound_rom = gunsmoke_sound.data();
  bg_tiles = gunsmoke_bg.data();
  sprite_gfx = gunsmoke_sprites.data();

  // chars drawn in pen 0 only: skipped where pen 0 is transparent
  for (uint16_t c = 0; c < gunsmoke_chars.size(); c++) {
    bool blank = true;
    for (int r = 0; r < 8; r++) {
      blank = blank && chars[c][r] == 0;
    }
    if (blank) {
      blank_chars[c >> 5] |= 1u << (c & 31);
    }
  }
}

void gunsmoke::reset() {
  machineBase::reset();
  c804 = 0;
  d806 = 0;
  memset(scroll, 0, sizeof(scroll));
  sound_latch = 0;
  irq_pending = false;
  ym[0].reset();
  ym[1].reset();
  fm[0].reset();
  fm[1].reset();
  mapBank();
}

// Main CPU: ROM, the bank window 8000-bfff (remapped on the c804 write),
// fg RAM and work + sprite RAM through the map; scroll registers and I/O
// are left for ioRead / ioWrite. Sound CPU: ROM and RAM.
void gunsmoke::start() {
  Z80Map &main = maps[0];
  main.mapRead(0x0000, ROM_END - 1, rom_fixed);
  mapBank();
  main.mapRead(0xd000, 0xd7ff, memory + FG_CODE);
  main.mapWrite(0xd000, 0xd7ff, memory + FG_CODE);
  main.mapRead(0xe000, 0xffff, memory + RAM);
  main.mapWrite(0xe000, 0xffff, memory + RAM);

  Z80Map &sound = maps[1];
  sound.mapRead(0x0000, SOUND_ROM_END - 1, sound_rom);
  sound.mapRead(0xc000, 0xc7ff, memory + SOUND_RAM);
  sound.mapWrite(0xc000, 0xc7ff, memory + SOUND_RAM);

  selectCpu(0, maps[0]);
}

void gunsmoke::mapBank() {
  maps[0].mapRead(ROM_END, BANK_END - 1, rom_page[(c804 >> C804_BANK_SHIFT) & C804_BANK_MASK]);
}

unsigned char HAL_HOT_CODE gunsmoke::ioRead(unsigned short Addr) {
  if (current_cpu) {
    return rdSound(Addr);
  }
  if (Addr >= 0xd800 && Addr <= 0xd802) {
    return scroll[Addr - 0xd800];
  }
  return rdInput(Addr);
}

unsigned char gunsmoke::rdInput(unsigned short Addr) {
  const unsigned int keys = input->buttons_get();
  switch (Addr) {
    case 0xc000: { // SYSTEM: b3 VBLANK (unconnected, high)
      unsigned char v = PORT_IDLE;
      if (keys & BUTTON_COIN) { // level: the game debounces it
        v &= ~SYS_COIN1;
      }
      if (keys & BUTTON_START) {
        v &= ~SYS_START1;
      }
      return v;
    }
    case 0xc001: { // P1: three fire buttons, FIRE shoots forward
      unsigned char v = PORT_IDLE;
      if (keys & BUTTON_RIGHT) {
        v &= ~P1_RIGHT;
      }
      if (keys & BUTTON_LEFT) {
        v &= ~P1_LEFT;
      }
      if (keys & BUTTON_DOWN) {
        v &= ~P1_DOWN;
      }
      if (keys & BUTTON_UP) {
        v &= ~P1_UP;
      }
      if (keys & BUTTON_L1) {
        v &= ~P1_FIRE_LEFT;
      }
      if (keys & BUTTON_FIRE) {
        v &= ~P1_FIRE_FORWARD;
      }
      if (keys & BUTTON_R1) {
        v &= ~P1_FIRE_RIGHT;
      }
      return v;
    }
    case 0xc003:
      return GUNSMOKE_DIP_A;
    case 0xc004:
      return GUNSMOKE_DIP_B;
  }
  if (Addr >= PROTECTION_FIRST && Addr < PROTECTION_FIRST + sizeof(PROTECTION)) {
    return PROTECTION[Addr - PROTECTION_FIRST];
  }
  return PORT_IDLE;
}

void HAL_HOT_CODE gunsmoke::ioWrite(unsigned short Addr, unsigned char Value) {
  if (current_cpu) {
    wrSound(Addr, Value);
    return;
  }
  if (Addr >= 0xd800 && Addr <= 0xd802) {
    scroll[Addr - 0xd800] = Value;
    return;
  }

  switch (Addr) {
    case 0xc800:
      sound_latch = Value;
      game_started = 1; // first command comes right after the boot test
      return;
    case 0xc804: // also coin counters, flip (upright: unused), sound reset (ignored by MAME)
      c804 = Value;
      mapBank();
      return;
    case 0xd806:
      d806 = Value;
      return;
  }
}

unsigned char gunsmoke::rdSound(unsigned short Addr) {
  return Addr == 0xc800 ? sound_latch : 0x00;
}

void gunsmoke::wrSound(unsigned short Addr, unsigned char Value) {
}

void gunsmoke::runSound() {
}

void gunsmoke::run_frame() {
  for (int q = 0; q < SOUND_IRQS; q++) {
    selectCpu(0, maps[0]);
    for (int i = 0; i < MAIN_STEPS; i++) {
      // irq0_line_hold: the main loop runs with DI and only briefly EI
      if (irq_pending && (cpu[0].IFF & IFF_1)) {
        IntZ80(&cpu[0], INT_RST38);
        irq_pending = false;
      }
      StepZ80(&cpu[0]);
    }
    runSound();
  }

  latchVideo();
  irq_pending = true;
}

void gunsmoke::latchVideo() {
}

void gunsmoke::prepare_frame() {
}

void gunsmoke::render_row(short row) {
}

#ifdef LED_PIN
// logo colors (quantized logos/gunsmoke.png)
static constexpr CRGB OCHRE = CRGB(0xcc9900);
static constexpr CRGB YELLOW = CRGB(0xeecc00);
static constexpr CRGB RED = CRGB(0xee0000);
static constexpr CRGB CREAM = CRGB(0xeeee99);

const CRGB gunsmoke::MENU_LEDS[NUM_LEDS] = {OCHRE, YELLOW, RED, CREAM, RED, YELLOW, OCHRE};

// logo colors, red while the player is hit
void gunsmoke::gameLeds(CRGB *leds) {
  const bool flash = led_flash != 0;
  if (flash) {
    led_flash--;
  }
  ledSolidIf(leds, flash, LED_RED, MENU_LEDS);
}
#endif

void gunsmoke::renderAudio(int16_t *out, int n) {
}

#endif // GAME_GUNSMOKE
