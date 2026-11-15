#include "../../catalog.h"
#ifdef GAME_GRAVITAR

#include "gravitar.h"
#include "gravitar_rom.h"
#include "gravitar_vrom.h"

// memory map (MAME bwidow_map), full 16 bit bus
enum : uint16_t {
  RAM_LOW_END = 0x0400,
  RAM_END = 0x0800,
  GV_VRAM = 0x2000,
  GV_VRAM_SIZE = 0x0800,
  GV_VROM = 0x2800, // 0x2800-0x5fff
  GV_VROM_SIZE = 0x3800,
  POKEY1 = 0x6000, // 0x6000-0x67ff, POKEY 2 0x6800-0x6fff
  EAROM_READ = 0x7000,
  IN0 = 0x7800,
  IN3 = 0x8000,
  IN4 = 0x8800,
  MISC = 0x8800, // write
  AVG_GO = 0x8840,
  AVG_RESET = 0x8880,
  IRQ_ACK = 0x88c0,
  EAROM_CONTROL = 0x8900,
  EAROM_WRITE = 0x8940, // 0x8940-0x897f, offset = EAROM address
  ROM = 0x9000,         // 0x9000-0xefff
  ROM_RELOAD = 0xf000,  // 0xf000-0xffff repeats 0xe000-0xefff (vectors)
};
// 0x8980-0x89ed watchdog: ignored

// IN0, active low unless noted
enum : uint8_t {
  IN0_COIN1 = 0x02,
  IN0_IDLE = 0x3f, // coins, service, diag step
  IN0_AVG_DONE = 0x40,
  IN0_CLOCK_3K = 0x80,
};
// 0x8800 write, active low
enum : uint8_t { LAMP_START = 0x10 };

gravitar::gravitar()
  : bwidowMachine(main_read, main_write, {GV_VRAM, GV_VRAM_SIZE, GV_VROM, GV_VROM_SIZE},
                  gravitar_layout::SCREEN,
#ifdef HAL_VIDEO_NATIVE
                  gravitar_layout::SCREEN_NATIVE, gravitar_layout::NATIVE_WIDTH,
#endif
                  GRAVITAR_DSW0, GRAVITAR_DSW1),
    gravitar_rom(gravitar_rom_blob),
    gravitar_vrom(gravitar_vrom_blob) {
  static_assert(RAM_HIGH_OFS + RAM_END - RAM_LOW_END <= RAMSIZE, "Gravitar RAM does not fit");
  static_assert(GV_VRAM_SIZE <= MAX_VRAM_SIZE, "Gravitar VRAM exceeds MAX_VRAM_SIZE");
  rom = gravitar_rom.data();
  vrom = gravitar_vrom.data();
}

// RAM, VRAM, vector ROM and ROM in the 6502's map; the I/O pages between
// them go to main_read / main_write
void gravitar::mapMemory() {
  cpu_map.mapRead(0, RAM_LOW_END - 1, memory);
  cpu_map.mapWrite(0, RAM_LOW_END - 1, memory);
  cpu_map.mapRead(RAM_LOW_END, RAM_END - 1, memory + RAM_HIGH_OFS);
  cpu_map.mapWrite(RAM_LOW_END, RAM_END - 1, memory + RAM_HIGH_OFS);
  cpu_map.mapRead(GV_VRAM, GV_VRAM + GV_VRAM_SIZE - 1, memory + VRAM_OFS);
  cpu_map.mapWrite(GV_VRAM, GV_VRAM + GV_VRAM_SIZE - 1, memory + VRAM_OFS);
  cpu_map.mapRead(GV_VROM, GV_VROM + GV_VROM_SIZE - 1, vrom);
  cpu_map.mapRead(ROM, ROM_RELOAD - 1, rom);
  cpu_map.mapRead(ROM_RELOAD, 0xffff, rom + ROM_RELOAD - 0x1000 - ROM);
}

void gravitar::reset() {
  mapMemory();  // before dvgMachine::reset() reads the reset vector
  bwidowMachine::reset();
  misc = 0xff;
}

uint8_t gravitar::in0() const {
  uint8_t v = IN0_IDLE;
  if (input->buttons_get() & BUTTON_COIN) {
    v &= ~IN0_COIN1;
  }
  return v | (avg_done() ? IN0_AVG_DONE : 0) | (clock_3k() ? IN0_CLOCK_3K : 0);
}

uint8_t gravitar::main_read(m6502_t *cpu, uint16_t a) {
  gravitar *g = static_cast<gravitar *>(cpu->user);
  if ((a & 0xf000) == POKEY1) {
    return g->pokey_read((a >> 11) & 1, a & 0x0f);
  }
  switch (a) {
    case EAROM_READ: return g->earom.read();
    case IN0: return g->in0();
    case IN3: return gravitar_in3(g->input->buttons_get());
    case IN4: return gravitar_in4(g->input->buttons_get());
  }
  return 0;
}

void gravitar::main_write(m6502_t *cpu, uint16_t a, uint8_t v) {
  gravitar *g = static_cast<gravitar *>(cpu->user);
  if ((a & 0xf000) == POKEY1) {
    g->pokey_write((a >> 11) & 1, a & 0x0f, v);
    return;
  }
  if ((a & ~0x3f) == EAROM_WRITE) {
    g->earom.latch(a & 0x3f, v);
    return;
  }
  switch (a) {
    case MISC: g->misc = v; break;
    case AVG_GO: g->go(); break;
    case AVG_RESET: g->avg_reset(); break;
    case IRQ_ACK: g->irq_ack(); break;
    case EAROM_CONTROL: g->earom_control(v); break;
  }
}

#ifdef LED_PIN
// logo colors: planet blue, red, orange
static constexpr CRGB GRAVITAR_LED_BLUE(0x0063d1), GRAVITAR_LED_RED(0xcf2100);
static constexpr CRGB GRAVITAR_LED_ORANGE(0xffaa28);
static const uint8_t LED_MIDDLE = NUM_LEDS / 2;

const CRGB gravitar::MENU_LEDS[NUM_LEDS] = {
    GRAVITAR_LED_BLUE, GRAVITAR_LED_RED, GRAVITAR_LED_ORANGE, GRAVITAR_LED_ORANGE,
    GRAVITAR_LED_ORANGE, GRAVITAR_LED_RED, GRAVITAR_LED_BLUE};

// the start lamp (blinking in attract) lights the middle LED white
void gravitar::gameLeds(CRGB *leds) {
  ledShow(leds, MENU_LEDS);
  if (!(misc & LAMP_START)) {
    leds[LED_MIDDLE] = CRGB::White;
  }
}
#endif

#endif // GAME_GRAVITAR
