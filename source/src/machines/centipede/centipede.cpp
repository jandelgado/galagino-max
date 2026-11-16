#include "../../catalog.h"
#ifdef GAME_CENTIPEDE

#include "centipede.h"
#include "centipede_rom.h"
#include "centipede_gfx.h"
#include "../../emulation/pokey.h"

// memory map (MAME centiped_base_map + centiped_map), 14 bit address bus
enum : uint16_t {
  ADDR_MASK = 0x3fff,
  RAM_END = 0x0800, // work RAM, playfield, sprites
  DSW1 = 0x0800,
  DSW2 = 0x0801,
  IN0 = 0x0c00,
  IN1 = 0x0c01,
  IN2 = 0x0c02,
  IN3 = 0x0c03,
  POKEY_BASE = 0x1000,
  PALETTE_BASE = 0x1400,
  EAROM_WRITE = 0x1600, // 0x1600-0x163f: address + data
  EAROM_CONTROL = 0x1680,
  EAROM_READ = 0x1700, // 0x1700-0x173f
  EAROM_SIZE = 0x40,
  IRQ_ACK = 0x1800,
  OUTLATCH = 0x1c00,  // 0x1c00-0x1c07, data bit 7
  ROM_BASE = 0x2000,
  REG_BLOCK_MASK = 0xfff0, // POKEY and palette decode 16 registers
};

// POKEY register offsets beyond AUDF1..AUDC4 (0-7)
enum : uint8_t { POKEY_AUDCTL = 0x08, POKEY_RANDOM = 0x0a, POKEY_SKCTL = 0x0f };
static const uint8_t AUDCTL_POLY9 = 0x80;
static const uint8_t SK_RESET = 0x03; // SKCTL bits, both clear = reset

// outlatch bits, MAME centiped_base: 0-2 coin counters, 3-4 START lamps
// (active low), 7 flip
enum : uint8_t { OUTLATCH_COIN = 0, OUTLATCH_LAMP = 3 };
static const uint8_t COIN_LED_FRAMES = 30; // counter pulse is too short to see
static const uint8_t OUTLATCH_DATA = 0x80;

// active low input bits
enum : uint8_t {
  IN1_START1 = 0x01,
  IN1_FIRE1 = 0x04,
  IN1_COIN1 = 0x20,
  IN3_UP = 0x10,
  IN3_DOWN = 0x20,
  IN3_LEFT = 0x40,
  IN3_RIGHT = 0x80,
};
// IN0 active high bits
enum : uint8_t { IN0_SERVICE_OFF = 0x20, IN0_VBLANK = 0x40 };

// MAME centiped_paletteram_w: inverted bits, bit 3 low dims blue, else green
static void centipede_rgb(uint8_t d, uint8_t &r, uint8_t &g, uint8_t &b) {
  r = (d & 1) ? 0 : 0xff;
  g = (d & 2) ? 0 : 0xff;
  b = (d & 4) ? 0 : 0xff;
  if (!(d & 8)) {
    if (b) {
      b = 0xc0;
    } else if (g) {
      g = 0xc0;
    }
  }
}

static const uint16_t VIDEO_RAM = 0x0400; // playfield 0x3c0 + sprites 0x40

centipede::centipede()
  : centipedeBoard(LAYOUT, palette_ram),
    centipede_tiles(centipede_tiles_blob),
    centipede_sprites(centipede_sprites_blob),
    centipede_rom(centipede_rom_blob) {
  m_cpu.read = main_read;
  m_cpu.write = main_write;
  rom = centipede_rom.data();
  tiles = centipede_tiles.data();
  sprites = centipede_sprites.data();
}

// RAM and ROM in the 6502's map, in each of the 4 mirrors of the 14 bit
// bus; the I/O pages between them go to main_read / main_write
void centipede::mapMemory() {
  static const uint32_t MIRROR = ADDR_MASK + 1;
  for (uint32_t base = 0; base < 0x10000; base += MIRROR) {
    map.mapRead(base, base + RAM_END - 1, memory);
    map.mapWrite(base, base + RAM_END - 1, memory);
    map.mapRead(base + ROM_BASE, base + ADDR_MASK, rom);
  }
  m_cpu.map = map.pages();
}

void centipede::reset() {
  machineBase::reset();
  resetBoard();
  random_base = 0;
  memset(palette_ram, 0, sizeof(palette_ram));
  mapMemory();  // before the reset vector is read
  m6502_reset(&m_cpu);
}

uint8_t centipede::in1() const {
  const uint8_t k = input->buttons_get();
  uint8_t v = 0xff;
  if (k & BUTTON_START) {
    v &= ~IN1_START1;
  }
  if (k & BUTTON_FIRE) {
    v &= ~IN1_FIRE1;
  }
  if (k & BUTTON_COIN) {
    v &= ~IN1_COIN1;
  }
  return v;
}

uint8_t centipede::in3() const {
  const uint8_t k = input->buttons_get();
  uint8_t v = 0xff;
  if (k & BUTTON_UP) {
    v &= ~IN3_UP;
  }
  if (k & BUTTON_DOWN) {
    v &= ~IN3_DOWN;
  }
  if (k & BUTTON_LEFT) {
    v &= ~IN3_LEFT;
  }
  if (k & BUTTON_RIGHT) {
    v &= ~IN3_RIGHT;
  }
  return v;
}

uint8_t centipede::main_read(m6502_t *cpu, uint16_t a) {
  centipede *s = static_cast<centipede *>(cpu->user);
  a &= ADDR_MASK;
  switch (a) {
    case DSW1: return CENTIPEDE_DSW1;
    case DSW2: return CENTIPEDE_DSW2;
    case IN0: return IN0_SERVICE_OFF | (s->in_vblank ? IN0_VBLANK : 0); // trackball idle, upright
    case IN1: return s->in1();
    case IN2: return 0x00; // trackball idle
    case IN3: return s->in3();
  }

  // RANDOM is the only POKEY read the game needs; pots etc. read 0
  if ((a & REG_BLOCK_MASK) == POKEY_BASE) {
    if ((a & 0x0f) != POKEY_RANDOM) {
      return 0;
    }
    // polys hold at 0 in reset and restart on release; the game checks
    // that two reads during reset match, else it inflates the credits and
    // traps in the IRQ handler (0x38ac)
    const bool poly9 = s->soundregs[Pokey::REG_AUDCTL] & AUDCTL_POLY9;
    const uint32_t clock = s->pokey_running() ? s->cpu_clock() - s->random_base : 0;
    return Pokey::random(clock, poly9);
  }

  if (a >= EAROM_READ && a < EAROM_READ + EAROM_SIZE) {
    return s->earom.read();
  }
  return 0;
}

void centipede::main_write(m6502_t *cpu, uint16_t a, uint8_t v) {
  centipede *s = static_cast<centipede *>(cpu->user);
  a &= ADDR_MASK;
  // POKEY: AUDF1..AUDC4, AUDCTL, SKCTL go to soundregs (layout in pokey.h)
  if ((a & REG_BLOCK_MASK) == POKEY_BASE) {
    const uint8_t r = a & 0x0f;
    if (r <= POKEY_AUDCTL) {
      s->soundregs[r] = v;
    } else if (r == POKEY_SKCTL) {
      if (!s->pokey_running() && (v & SK_RESET)) {
        s->random_base = s->cpu_clock();
      }
      s->soundregs[Pokey::REG_SKCTL] = v;
    }
    return;
  }

  if ((a & REG_BLOCK_MASK) == PALETTE_BASE) {
    s->palette_ram[a & 0x0f] = v;
    return;
  }
  if (a >= EAROM_WRITE && a < EAROM_WRITE + EAROM_SIZE) {
    s->earom.latch(a, v);
    return;
  }
  if (a == EAROM_CONTROL) {
    s->earom.control(v);
    return;
  }
  if (a == IRQ_ACK) {
    cpu->irq = 0;
    return;
  }
  // outlatch: only START1 lamp and coin counters, for the LEDs; flip ignored
  if (a == OUTLATCH + OUTLATCH_LAMP) {
    s->start_lamp = !(v & OUTLATCH_DATA);
  } else if (a >= OUTLATCH + OUTLATCH_COIN && a < OUTLATCH + OUTLATCH_LAMP && (v & OUTLATCH_DATA)) {
    s->coin_leds = COIN_LED_FRAMES;
  }
  // 0x2000 watchdog: ignored
}

bool centipede::pokey_running() const {
  return soundregs[Pokey::REG_SKCTL] & SK_RESET;
}

// tiles: 0x3f code, 0x40 flip x (panel rows), 0x80 flip y (panel pixels);
// sprites flip x too. Palette 4-7 tiles, 12-15 sprites, no color banks.
const centipedeBoard::Layout centipede::LAYOUT = {
    VIDEO_RAM, sizeof(centipede::palette_ram), centipede_rgb, 4, 12, 1, 0x3f, 0x40, 0x80, 0x40, 1,
#ifdef LED_PIN
    // centipede head/body 0x00-0x07, player 0x08, spider 0x0a-0x0d
    0x08, 0x08, 0x0a, 0x0d, centipede::MENU_LEDS,
#endif
};

#ifdef LED_PIN
// logo colors
static constexpr CRGB CENTIPEDE_LED_GREEN(0x50b147), CENTIPEDE_LED_LIGHTGREEN(0x90c734),
    CENTIPEDE_LED_YELLOW(0xfcd736), CENTIPEDE_LED_BRIGHTYELLOW(0xfdfa59);

const CRGB centipede::MENU_LEDS[NUM_LEDS] = {
    CENTIPEDE_LED_GREEN, CENTIPEDE_LED_LIGHTGREEN, CENTIPEDE_LED_YELLOW, CENTIPEDE_LED_BRIGHTYELLOW,
    CENTIPEDE_LED_YELLOW, CENTIPEDE_LED_LIGHTGREEN, CENTIPEDE_LED_GREEN};

#endif

#endif // GAME_CENTIPEDE
