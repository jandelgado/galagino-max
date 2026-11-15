#include <stddef.h>
#include <stdio.h>
#include <string.h>
#include <unity.h>

// Black Widow with its plain RAM and ROM served by the 6502 memory map: the
// game must do exactly what it did with its own address compare chain.
// RAM, VRAM, CPU, sound registers and machine state hash to the values
// recorded with the old handlers, in attract and with coin, start, stick
// and fire input. ROM headers come from romconv; without them the tests
// are skipped.
#if __has_include("../../src/machines/bwidow/bwidow_rom.h")
#define HAVE_ROM 1
#define GAME_BWIDOW
#include "../../src/emulation/lzma/LzmaDec.c"
#include "../../src/emulation/arena.cpp"
#include "../../src/cpus/m6502/m6502.c"
#include "../../src/emulation/vector2d.cpp"
#include "../../src/emulation/avg.cpp"
#include "../../src/emulation/dvg.cpp"
#define SK_RESET POKEY_SK_RESET // bwidowMachine.cpp has its own
#include "../../src/emulation/pokey.cpp"
#undef SK_RESET
#include "../../src/machines/bwidow/bwidow_layout.cpp"
#define private public
#define protected public
#include "../../src/machines/dvgMachine.cpp"
#include "../../src/machines/bwidow/bwidowMachine.cpp"
#include "../../src/machines/bwidow/bwidow.cpp"
#undef private
#undef protected
#endif

void setUp(void) {}
void tearDown(void) {}

#ifdef HAVE_ROM
static unsigned int keys;
unsigned int Input::buttons_get(void) { return keys; }
bool Input::demoSoundsOff(void) { return false; }
extern "C" void ResetZ80(Z80 *) {}

static Input input;
static unsigned short frame_buffer[240 * 8];
static sprite_S sprites[128];
static unsigned char memory[RAMSIZE];
static bwidow *machine;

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
  memset(memory, 0, sizeof(memory));
  machine = new bwidow();
  machine->init(&input, frame_buffer, sprites, memory);
  machine->reset();
  machine->start();
  machine->start();
}

// CPU, RAM, sound registers and machine state after `frames` frames
static uint32_t run(int frames, bool play) {
  boot();
  uint32_t seed = 3;
  for (int f = 0; f < frames; f++) {
    keys = 0;
    if (play) {
      seed = seed * 1664525u + 1013904223u;
      // move stick and aim stick
      static const unsigned int moves[4] = {BUTTON_LEFT | BUTTON_A, BUTTON_RIGHT | BUTTON_X,
                                            BUTTON_UP | BUTTON_B, BUTTON_DOWN | BUTTON_Y};
      keys = f % 2400 >= 400 && f % 2400 < 406 ? BUTTON_COIN : 0;
      keys |= f % 2400 >= 500 && f % 2400 < 506 ? BUTTON_START : 0;
      keys |= f % 2400 > 600 ? moves[(seed >> 20) & 3] : 0;
      keys |= f % 2400 > 600 && ((seed >> 24) & 3) == 0 ? BUTTON_FIRE : 0;
    }
    machine->run_frame();
  }
  keys = 0;

  // registers up to the hooks: pc, a, x, y, sp, p
  uint32_t h = hash(2166136261u, &machine->m_cpu, offsetof(m6502_t, read));
  h = hash(h, &machine->m_cpu.irq, 2);
  h = hash(h, memory, sizeof(memory));
  h = hash(h, machine->soundregs, sizeof(machine->soundregs));
  h = hash(h, &machine->earom, sizeof(machine->earom));
  const uint8_t state[] = {machine->flip, machine->allpot[0], machine->allpot[1], machine->misc};
  h = hash(h, state, sizeof(state));
  h = hash(h, machine->random_base, sizeof(machine->random_base));
  h = hash(h, &machine->stick_state, sizeof(machine->stick_state));
  h = hash(h, &machine->avg_done_at, sizeof(machine->avg_done_at));
  return hash(h, &machine->cycles, sizeof(machine->cycles));
}

static uint32_t check(int frames, bool play, uint32_t expect) {
  const uint32_t h = run(frames, play);
  printf("bwidow %d frames%s: hash 0x%08x\n", frames, play ? " play" : "", h);
  TEST_ASSERT_EQUAL_HEX32(expect, h);
  return h;
}

static void test_bwidow(void) {
  check(6000, false, 0xfdaaff48);
  const uint32_t attract = check(12000, false, 0x1ef3641c);
  const uint32_t play = check(12000, true, 0x81e90472);
  TEST_ASSERT_NOT_EQUAL(attract, play);
}
#endif

int main(int, char **) {
  UNITY_BEGIN();
#ifdef HAVE_ROM
  RUN_TEST(test_bwidow);
#endif
  return UNITY_END();
}
