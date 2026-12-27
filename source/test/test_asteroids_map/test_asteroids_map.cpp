#include <stddef.h>
#include <stdio.h>
#include <string.h>
#include <unity.h>

// Asteroids with its plain RAM and ROM served by the 6502 memory map: the
// game must do exactly what it did with its own address compare chain.
// RAM, VRAM, CPU, sound registers and the output latch hash to the values
// recorded with the old handlers, in attract and with coin, start, stick
// and fire input. ROM headers come from romconv; without them the tests
// are skipped.
#if __has_include("../../src/machines/asteroids/asteroids_rom.h")
#define HAVE_ROM 1
#define GAME_ASTEROIDS
#include "../../src/emulation/lzma/LzmaDec.c"
#include "../../src/emulation/arena.cpp"
#include "../../src/cpus/m6502/m6502.c"
#include "../../src/emulation/vector2d.cpp"
#include "../../src/emulation/dvg.cpp"
#include "../../src/emulation/discrete.cpp"
#include "../../src/machines/asteroids/asteroids_sound.cpp"
#define private public
#define protected public
#include "../../src/machines/dvgMachine.cpp"
#include "../../src/machines/asteroids/asteroids_board.cpp"
#include "../../src/machines/asteroids/asteroids.cpp"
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
static asteroids *machine;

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
  machine = new asteroids();
  machine->init(&input, frame_buffer, sprites, memory);
  machine->reset();
  machine->start();
  machine->start();
}

// CPU, RAM, sound registers and latch state after `frames` frames
static uint32_t run(int frames, bool play) {
  boot();
  uint32_t seed = 3, in_game = 0;
  for (int f = 0; f < frames; f++) {
    keys = 0;
    if (play) {
      seed = seed * 1664525u + 1013904223u;
      static const unsigned int moves[4] = {BUTTON_LEFT, BUTTON_RIGHT, BUTTON_UP, 0};
      keys = f % 2400 >= 400 && f % 2400 < 406 ? BUTTON_COIN : 0;
      keys |= f % 2400 >= 500 && f % 2400 < 506 ? BUTTON_START : 0;
      keys |= f % 2400 > 600 ? moves[(seed >> 20) & 3] : 0;
      keys |= f % 2400 > 600 && ((seed >> 24) & 3) == 0 ? BUTTON_FIRE : 0;
    }
    machine->run_frame();
    in_game += machine->in_game();
  }
  keys = 0;
  printf("asteroids: %u frames in game\n", in_game);

  // registers up to the hooks: pc, a, x, y, sp, p
  uint32_t h = hash(2166136261u, &machine->m_cpu, offsetof(m6502_t, read));
  h = hash(h, &machine->m_cpu.irq, 2);
  h = hash(h, memory, sizeof(memory));
  h = hash(h, machine->soundregs, sizeof(machine->soundregs));
  const uint8_t state[] = {machine->ramsel, machine->lamps};
  h = hash(h, state, sizeof(state));
  return hash(h, &machine->cycles, sizeof(machine->cycles));
}

static uint32_t check(int frames, bool play, uint32_t expect) {
  const uint32_t h = run(frames, play);
  printf("asteroids %d frames%s: hash 0x%08x\n", frames, play ? " play" : "", h);
  TEST_ASSERT_EQUAL_HEX32(expect, h);
  return h;
}

static void test_asteroids(void) {
  check(6000, false, 0xde5194ab);
  const uint32_t attract = check(12000, false, 0x7e91c75d);
  const uint32_t play = check(12000, true, 0x64a18799);
  TEST_ASSERT_NOT_EQUAL(attract, play);
}

static void frames(int n, unsigned int k) {
  keys = k;
  for (int i = 0; i < n; i++) {
    machine->run_frame();
  }
  keys = 0;
}

// a scoring game ends in the initials entry (either flag byte positive);
// START is coin and start there, so FIRE or B confirm a letter
static void test_enter_initials(void) {
  static const uint16_t ENTRY = 0x32, LETTER = 0x31;  // zero page
  boot();
  frames(400, 0);
  frames(6, BUTTON_COIN);
  frames(94, 0);
  frames(6, BUTTON_START);
  frames(200, 0);
  TEST_ASSERT_TRUE(machine->in_game());
  for (int f = 0; machine->in_game() && f < 20000; f++) {
    frames(1, f % 12 < 4 ? BUTTON_FIRE : f / 60 % 2 ? BUTTON_LEFT : 0);
  }
  TEST_ASSERT_FALSE(machine->in_game());
  frames(30, 0);
  TEST_ASSERT_BITS_LOW(0x80, memory[ENTRY] & memory[ENTRY + 1]);
  for (int letter = 0; letter < 3; letter++) {
    TEST_ASSERT_EQUAL(letter, memory[LETTER]);
    frames(10, letter & 1 ? BUTTON_B : BUTTON_FIRE);
    frames(10, 0);
  }
  TEST_ASSERT_BITS_HIGH(0x80, memory[ENTRY] & memory[ENTRY + 1]);
}

// RAMSEL swaps player RAM 0x200 and 0x300 (player 2 only, the hash runs
// never set it), also in the mirror at 0x8000
static void test_ramsel(void) {
  boot();
  m6502_t *cpu = &machine->m_cpu;
  m6502_wr(cpu, OUTLATCH, OUTLATCH_RAMSEL);
  m6502_wr(cpu, 0x0210, 0x5a);
  m6502_wr(cpu, 0x8310, 0xa5);
  TEST_ASSERT_EQUAL_HEX8(0x5a, memory[0x0310]);
  TEST_ASSERT_EQUAL_HEX8(0xa5, memory[0x0210]);
  TEST_ASSERT_EQUAL_HEX8(0x5a, m6502_rd(cpu, 0x8210));
  TEST_ASSERT_EQUAL_HEX8(0xa5, m6502_rd(cpu, 0x0310));

  m6502_wr(cpu, OUTLATCH, 0);
  m6502_wr(cpu, 0x0220, 0x11);
  TEST_ASSERT_EQUAL_HEX8(0x11, memory[0x0220]);
  TEST_ASSERT_EQUAL_HEX8(0xa5, m6502_rd(cpu, 0x8210));
  TEST_ASSERT_EQUAL_HEX8(0x5a, m6502_rd(cpu, 0x0310));
}
#endif

int main(int, char **) {
  UNITY_BEGIN();
#ifdef HAVE_ROM
  RUN_TEST(test_asteroids);
  RUN_TEST(test_enter_initials);
  RUN_TEST(test_ramsel);
#endif
  return UNITY_END();
}
