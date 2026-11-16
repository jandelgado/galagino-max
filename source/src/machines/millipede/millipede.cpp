#include "../../catalog.h"
#ifdef GAME_MILLIPEDE

#include "millipede.h"
#include "millipede_rom.h"
#include "millipede_gfx.h"
#include "../../emulation/pokey.h"

// memory map (MAME milliped_map), 15 bit address bus
enum : uint16_t {
  ADDR_MASK = 0x7fff,
  WORK_END = 0x0400,
  POKEY1 = 0x0400, // ALLPOT reads DSW1
  POKEY2 = 0x0800, // ALLPOT reads DSW2
  VIDEO_BASE = 0x1000,
  VIDEO_END = 0x1400,
  IN0 = 0x2000,
  IN1 = 0x2001,
  IN2 = 0x2010,
  IN3 = 0x2011,
  EAROM_READ = 0x2030,
  PALETTE_BASE = 0x2480, // 0x2480-0x249f
  PALETTE_SIZE = 0x20,
  OUTLATCH = 0x2500,     // 0x2500-0x2507, data bit 7
  IRQ_ACK = 0x2600,
  EAROM_CONTROL = 0x2700,
  EAROM_WRITE = 0x2780,  // 0x2780-0x27bf: address + data
  EAROM_SIZE = 0x40,
  ROM_BASE = 0x4000,
  REG_BLOCK_MASK = 0xfff0, // POKEYs decode 16 registers
};

// POKEY register offsets beyond AUDF1..AUDC4 (0-7)
enum : uint8_t { POKEY_AUDCTL = 0x08, POKEY_ALLPOT = 0x08, POKEY_RANDOM = 0x0a, POKEY_SKCTL = 0x0f };
static const uint8_t AUDCTL_POLY9 = 0x80;
static const uint8_t SK_RESET = 0x03; // SKCTL bits, both clear = reset

// latch bits, LS259 D input: 0-2 coin counters, 3-4 START lamps (active
// low), 5 TBEN
enum : uint8_t { OUTLATCH_COIN = 0, OUTLATCH_LAMP = 3, OUTLATCH_TBEN = 5 };
static const uint8_t OUTLATCH_DATA = 0x80; // data bus bit 7
static const uint8_t COIN_LED_FRAMES = 30;  // counter pulse is too short to see

// input bits, active low unless noted
enum : uint8_t {
  IN0_FIRE = 0x10,
  IN0_START1 = 0x20,
  IN0_VBLANK = 0x40, // active high
  IN1_IDLE = 0x70,   // P2 fire/start, unused bit 6
  IN2_RIGHT = 0x01,
  IN2_LEFT = 0x02,
  IN2_DOWN = 0x04,
  IN2_UP = 0x08,
  IN2_COIN1 = 0x20,
  IN3_IDLE = 0xff, // P2 stick idle, upright, test switch off
};

// MAME milliped_set_color: inverted RGB 3-3-2 with resistor weights
static void millipede_rgb(uint8_t d, uint8_t &r, uint8_t &g, uint8_t &b) {
  const uint8_t n = ~d;
  r = 0x21 * ((n >> 5) & 1) + 0x47 * ((n >> 6) & 1) + 0x97 * ((n >> 7) & 1);
  g = 0x47 * ((n >> 3) & 1) + 0x97 * ((n >> 4) & 1);
  b = 0x21 * (n & 1) + 0x47 * ((n >> 1) & 1) + 0x97 * ((n >> 2) & 1);
}

millipede::millipede()
  : centipedeBoard(LAYOUT, palette_ram),
    millipede_tiles(millipede_tiles_blob),
    millipede_sprites(millipede_sprites_blob),
    millipede_rom(millipede_rom_blob) {
  m_cpu.read = main_read;
  m_cpu.write = main_write;
  rom = millipede_rom.data();
  tiles = millipede_tiles.data();
  sprites = millipede_sprites.data();
}

// work RAM, video RAM and ROM in the 6502's map, in both mirrors of the 15
// bit bus; the I/O pages between them go to main_read / main_write
void millipede::mapMemory() {
  static const uint32_t MIRROR = ADDR_MASK + 1;
  for (uint32_t base = 0; base < 0x10000; base += MIRROR) {
    map.mapRead(base, base + WORK_END - 1, memory);
    map.mapWrite(base, base + WORK_END - 1, memory);
    map.mapRead(base + VIDEO_BASE, base + VIDEO_END - 1, memory + VIDEO_RAM);
    map.mapWrite(base + VIDEO_BASE, base + VIDEO_END - 1, memory + VIDEO_RAM);
    map.mapRead(base + ROM_BASE, base + ADDR_MASK, rom);
  }
  m_cpu.map = map.pages();
}

void millipede::reset() {
  machineBase::reset();
  resetBoard();
  memset(random_base, 0, sizeof(random_base));
  memset(allpot, 0, sizeof(allpot));
  tben = false;
  memset(palette_ram, 0, sizeof(palette_ram));
  mapMemory();  // before the reset vector is read
  m6502_reset(&m_cpu);
}

// low nibble: P8 DIPs while TBEN is low, else the idle trackball counter (0)
uint8_t millipede::in0() const {
  const uint8_t k = input->buttons_get();
  uint8_t v = IN0_FIRE | IN0_START1 | (in_vblank ? IN0_VBLANK : 0) | (tben ? 0 : MILLIPEDE_P8_IN0);
  if (k & BUTTON_FIRE) {
    v &= ~IN0_FIRE;
  }
  if (k & BUTTON_START) {
    v &= ~IN0_START1;
  }
  return v;
}

uint8_t millipede::in1() const {
  return IN1_IDLE | (tben ? 0 : MILLIPEDE_P8_IN1);
}

uint8_t millipede::in2() const {
  const uint8_t k = input->buttons_get();
  uint8_t v = 0xff;
  if (k & BUTTON_RIGHT) {
    v &= ~IN2_RIGHT;
  }
  if (k & BUTTON_LEFT) {
    v &= ~IN2_LEFT;
  }
  if (k & BUTTON_DOWN) {
    v &= ~IN2_DOWN;
  }
  if (k & BUTTON_UP) {
    v &= ~IN2_UP;
  }
  if (k & BUTTON_COIN) {
    v &= ~IN2_COIN1;
  }
  return v;
}

bool millipede::pokey_running(int n) const {
  return soundregs[n * Pokey::REG_COUNT + Pokey::REG_SKCTL] & SK_RESET;
}

// ALLPOT (DIPs) and RANDOM are the only POKEY reads the game needs
uint8_t millipede::pokey_read(int n, uint8_t reg) {
  if (reg == POKEY_ALLPOT) {
    // MAME pokey ALLPOT: latched value while in reset, else the pots (DSW)
    if (pokey_running(n)) {
      allpot[n] = n ? MILLIPEDE_DSW2 : MILLIPEDE_DSW1;
    }
    return allpot[n];
  }
  if (reg == POKEY_RANDOM) {
    // polys hold at 0 in reset and restart on release, see centipede.cpp
    const bool poly9 = soundregs[n * Pokey::REG_COUNT + Pokey::REG_AUDCTL] & AUDCTL_POLY9;
    const uint32_t clock = pokey_running(n) ? cpu_clock() - random_base[n] : 0;
    return Pokey::random(clock, poly9);
  }
  return 0;
}

// AUDF1..AUDC4, AUDCTL, SKCTL go to soundregs (layout in pokey.h)
void millipede::pokey_write(int n, uint8_t reg, uint8_t v) {
  uint8_t *regs = soundregs + n * Pokey::REG_COUNT;
  if (reg <= POKEY_AUDCTL) {
    regs[reg] = v;
  } else if (reg == POKEY_SKCTL) {
    if (!pokey_running(n) && (v & SK_RESET)) {
      random_base[n] = cpu_clock();
    }
    regs[Pokey::REG_SKCTL] = v;
  }
}

uint8_t millipede::main_read(m6502_t *cpu, uint16_t a) {
  millipede *s = static_cast<millipede *>(cpu->user);
  a &= ADDR_MASK;
  switch (a & REG_BLOCK_MASK) {
    case POKEY1: return s->pokey_read(0, a & 0x0f);
    case POKEY2: return s->pokey_read(1, a & 0x0f);
  }

  switch (a) {
    case IN0: return s->in0();
    case IN1: return s->in1();
    case IN2: return s->in2();
    case IN3: return IN3_IDLE;
    case EAROM_READ: return s->earom.read();
  }
  return 0; // 0x3000-0x3fff: empty ROM socket
}

void millipede::main_write(m6502_t *cpu, uint16_t a, uint8_t v) {
  millipede *s = static_cast<millipede *>(cpu->user);
  a &= ADDR_MASK;
  switch (a & REG_BLOCK_MASK) {
    case POKEY1: s->pokey_write(0, a & 0x0f, v); return;
    case POKEY2: s->pokey_write(1, a & 0x0f, v); return;
  }

  if (a >= PALETTE_BASE && a < PALETTE_BASE + PALETTE_SIZE) {
    s->palette_ram[a - PALETTE_BASE] = v;
    return;
  }
  if (a >= EAROM_WRITE && a < EAROM_WRITE + EAROM_SIZE) {
    s->earom.latch(a, v);
    return;
  }
  // outlatch: TBEN, plus START1 lamp and coin counters for the LEDs;
  // VIDROT (flip) and CNTRLSEL (P2 controls) stay off on an upright one
  // player setup
  if (a == OUTLATCH + OUTLATCH_TBEN) {
    s->tben = v & OUTLATCH_DATA;
    return;
  }
  if (a == OUTLATCH + OUTLATCH_LAMP) {
    s->start_lamp = !(v & OUTLATCH_DATA);
    return;
  }
  if (a >= OUTLATCH + OUTLATCH_COIN && a < OUTLATCH + OUTLATCH_LAMP) {
    if (v & OUTLATCH_DATA) {
      s->coin_leds = COIN_LED_FRAMES;
    }
    return;
  }
  if (a == EAROM_CONTROL) {
    s->earom.control(v);
    return;
  }
  if (a == IRQ_ACK) {
    cpu->irq = 0;
  }
  // 0x2680 watchdog: ignored
}

// tiles: 0x7f code (bit 6 gfx bank), bits 7-6 color bank, no flips;
// sprites flip y only (VIDROT off). Palette 0-15 tiles, 16-31 sprites.
const centipedeBoard::Layout millipede::LAYOUT = {
    VIDEO_RAM, sizeof(millipede::palette_ram), millipede_rgb, 0, 16, 4, 0x7f, 0, 0, 0, 2,
#ifdef LED_PIN
    // millipede head/body 0x00-0x03, player 0x05, spider 0x0a-0x0b
    0x04, 0x05, 0x0a, 0x0b, millipede::MENU_LEDS,
#endif
};

#ifdef LED_PIN
// logo colors
static constexpr CRGB MILLIPEDE_LED_RED(0xc91620), MILLIPEDE_LED_ORANGE(0xe19055),
    MILLIPEDE_LED_YELLOW(0xf4cc55), MILLIPEDE_LED_LIGHTYELLOW(0xfbe083);

const CRGB millipede::MENU_LEDS[NUM_LEDS] = {
    MILLIPEDE_LED_RED, MILLIPEDE_LED_ORANGE, MILLIPEDE_LED_YELLOW, MILLIPEDE_LED_LIGHTYELLOW,
    MILLIPEDE_LED_YELLOW, MILLIPEDE_LED_ORANGE, MILLIPEDE_LED_RED};

#endif

#endif // GAME_MILLIPEDE
