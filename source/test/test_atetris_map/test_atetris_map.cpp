#include <stddef.h>
#include <stdio.h>
#include <string.h>
#include <unity.h>

// Tetris with its plain RAM and ROM served by the 6502 memory map:
// the game must do exactly what it did with its own address compare chain.
// RAM, CPU, palette, latches and sound registers hash to the values recorded
// with the old handlers, in attract and with coin, start, stick and fire
// input. ROM headers come from romconv; without them the tests are skipped.
#if __has_include("../../src/machines/atetris/atetris_rom.h")
#define HAVE_ROM 1
#define ENABLE_ATETRIS
#include "../../src/emulation/lzma/LzmaDec.c"
#include "../../src/emulation/arena.cpp"
#include "../../src/cpus/z80/Z80.c"  // machineBase::reset
#include "../../src/cpus/m6502/m6502.c"
#define private public
#define protected public
#include "../../src/machines/atetris/atetris.cpp"
#undef private
#undef protected
#endif

void setUp(void) {}
void tearDown(void) {}

#ifdef HAVE_ROM
static Input input;
static unsigned short frame_buffer[240 * 8];
static sprite_S sprites[128];
static unsigned char memory[RAMSIZE];
static atetris *machine;
static unsigned int keys;

unsigned int Input::buttons_get(void) { return keys; }
bool Input::demoSoundsOff(void) { return false; }

// Z80 callbacks of machineBase, not used by a 6502 machine
extern "C" {
unsigned char OpZ80_INL(unsigned short) { return 0; }
unsigned char OpPrefixZ80_INL(unsigned short) { return 0; }
unsigned char RdZ80(unsigned short) { return 0; }
void WrZ80(unsigned short, unsigned char) {}
unsigned char InZ80(unsigned short) { return 0; }
void OutZ80(unsigned short, unsigned char) {}
void PatchZ80(Z80 *) {}
word LoopZ80(Z80 *) { return INT_QUIT; }
}

static uint32_t hash(uint32_t h, const void *data, size_t n) {
  const uint8_t *p = (const uint8_t *)data;
  for (size_t i = 0; i < n; i++) {
    h = (h ^ p[i]) * 16777619u;
  }
  return h;
}

// the machine's lifecycle as emulation_start() runs it
static void boot(void) {
  static bool arena = false;
  if (!arena) {
    Arena::init();
    arena = true;
  }
  delete machine;
  machine = nullptr;
  Arena::reset();  // as the menu does between games
  machine = new atetris();
  machine->init(&input, frame_buffer, sprites, memory);
  machine->reset();
  machine->start();
  machine->start();
}

static const uint16_t RAM_BYTES = 0x2300;  // work + video RAM, palette, EEPROM

// RAM, CPU registers, palette, latches and sound registers after `frames` frames
static uint32_t run(int frames, bool play) {
  boot();
  uint32_t seed = 3;
  for (int f = 0; f < frames; f++) {
    keys = 0;
    if (play) {
      seed = seed * 1664525u + 1013904223u;
      static const unsigned int dirs[4] = {BUTTON_UP, BUTTON_DOWN, BUTTON_LEFT, BUTTON_RIGHT};
      keys = f % 2400 >= 400 && f % 2400 < 410 ? BUTTON_COIN : 0;
      keys |= f % 2400 >= 500 && f % 2400 < 510 ? BUTTON_START : 0;
      keys |= f % 2400 > 600 ? dirs[(seed >> 20) & 3] : 0;
      keys |= f % 2400 > 600 && ((seed >> 24) & 3) == 0 ? BUTTON_FIRE : 0;
    }
    machine->run_frame();
  }
  keys = 0;

  // registers up to the hooks: pc, a, x, y, sp, p
  uint32_t h = hash(2166136261u, &machine->m_cpu, offsetof(m6502_t, read));
  h = hash(h, &machine->m_cpu.irq, 2);
  h = hash(h, memory, RAM_BYTES);
  h = hash(h, &machine->slapstic.state, 1);
  h = hash(h, &machine->slapstic.cur, 1);
  h = hash(h, &machine->slapstic.loaded, 1);
  h = hash(h, &machine->eeprom_unlocked, 1);
  h = hash(h, &machine->coin_leds, 1);
  h = hash(h, machine->allpot, sizeof(machine->allpot));
  h = hash(h, &machine->frame_cycles, sizeof(machine->frame_cycles));
  return hash(h, machine->soundregs, sizeof(machine->soundregs));
}

static uint32_t check(int frames, bool play, uint32_t expect) {
  const uint32_t h = run(frames, play);
  printf("atetris %d frames%s: hash 0x%08x\n", frames, play ? " play" : "", h);
  TEST_ASSERT_EQUAL_HEX32(expect, h);
  return h;
}

static void test_atetris(void) {
  check(6000, false, 0xfc86d2f1);
  const uint32_t attract = check(12000, false, 0xc942842b);
  const uint32_t play = check(12000, true, 0xcf097358);
  TEST_ASSERT_NOT_EQUAL(attract, play);
}

// the game never runs the alt sequence: its accesses outside the slapstic
// window must reach the slapstic, so the map is empty from the 0x7exx access
// until the sequence ends. The bank pages follow the switch.
static void test_slapstic_alt(void) {
  boot();
  m6502_t *cpu = &machine->m_cpu;
  static const uint8_t BANK_PAGE = 0x4000 >> MEM_PAGE_SHIFT;
  TEST_ASSERT_EQUAL_PTR(machine->rom + 0x4000, cpu->map->read[BANK_PAGE]);  // bank 3

  atetris::main_read(cpu, 0x6000);  // reset: active
  TEST_ASSERT_EQUAL_PTR(machine->map.pages(), cpu->map);
  atetris::main_read(cpu, 0x7e00);  // alt valid
  TEST_ASSERT_EQUAL_PTR(&m6502_no_map, cpu->map);
  atetris::main_read(cpu, 0x1fff);  // outside the window: alt select
  TEST_ASSERT_EQUAL_PTR(&m6502_no_map, cpu->map);
  atetris::main_read(cpu, 0x7b5c);  // load bank 0: alt commit
  TEST_ASSERT_EQUAL_PTR(machine->map.pages(), cpu->map);
  atetris::main_read(cpu, 0x6080);  // commit

  TEST_ASSERT_EQUAL_UINT8(0, machine->slapstic.bank());
  TEST_ASSERT_EQUAL_PTR(machine->rom, cpu->map->read[BANK_PAGE]);
}
#endif

int main(int, char **) {
  UNITY_BEGIN();
#ifdef HAVE_ROM
  RUN_TEST(test_atetris);
  RUN_TEST(test_slapstic_alt);
#endif
  return UNITY_END();
}
