#include <stddef.h>
#include <stdio.h>
#include <string.h>
#include <unity.h>

// Millipede with its plain RAM and ROM served by the 6502 memory map: the
// game must do exactly what it did with its own address compare chain. RAM,
// CPU, sound registers and latches hash to the values recorded with the old
// handlers, in attract and with coin, start, stick and fire input. ROM
// headers come from romconv; without them the tests are skipped.
#if __has_include("../../src/machines/millipede/millipede_rom.h")
#define HAVE_ROM 1
#define ENABLE_MILLIPEDE
#include "../../src/emulation/lzma/LzmaDec.c"
#include "../../src/emulation/arena.cpp"
#include "../../src/emulation/blit.cpp"
#include "../../src/cpus/z80/Z80.c"  // machineBase::reset
#include "../../src/cpus/m6502/m6502.c"
#define private public
#define protected public
#include "../../src/machines/centipede/centipede_board.cpp"
#include "../../src/machines/millipede/millipede.cpp"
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
static millipede *machine;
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

// FNV-1a
static uint32_t hash(uint32_t h, const void *data, size_t n) {
  const uint8_t *p = (const uint8_t *)data;
  for (size_t i = 0; i < n; i++) {
    h = (h ^ p[i]) * 16777619u;
  }
  return h;
}

static uint32_t hashCpu(uint32_t h, const m6502_t &c) {
  const uint32_t regs[] = {c.pc, c.a, c.x, c.y, c.sp, c.p, c.irq, c.nmi};
  return hash(h, regs, sizeof(regs));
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
  machine = new millipede();
  machine->init(&input, frame_buffer, sprites, memory);
  machine->reset();
  machine->start();
  machine->start();
}

// RAM, CPU registers, sound registers and latches after `frames` frames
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

  millipede *m = machine;
  uint32_t h = hashCpu(2166136261u, m->m_cpu);
  h = hash(h, memory, sizeof(memory));
  h = hash(h, m->palette_ram, sizeof(m->palette_ram));
  h = hash(h, m->soundregs, sizeof(m->soundregs));
  h = hash(h, m->random_base, sizeof(m->random_base));
  h = hash(h, m->allpot, sizeof(m->allpot));
  h = hash(h, &m->earom, sizeof(m->earom));
  const uint32_t state[] = {m->frame_cycles, m->total_cycles, m->tben, m->start_lamp, m->coin_leds};
  h = hash(h, state, sizeof(state));
  printf("millipede %d frames%s: hash 0x%08x\n", frames, play ? " play" : "", h);
  return h;
}

static void test_millipede(void) {
  const uint32_t attract = run(6000, false);
  const uint32_t attract2 = run(12000, false);
  const uint32_t play = run(12000, true);
  TEST_ASSERT_EQUAL_HEX32(0x0442e54a, attract);
  TEST_ASSERT_EQUAL_HEX32(0x146c412f, attract2);
  TEST_ASSERT_EQUAL_HEX32(0x3ab6bb65, play);
}

#include "../frame_trace.h"

// rendered frames, recorded before the cells / blit change
static void test_frames(void) {
  boot();
  checkFrames("millipede", machine, frame_buffer, keys, 0x57f02a6d);
}
#endif

int main(int, char **) {
  UNITY_BEGIN();
#ifdef HAVE_ROM
  RUN_TEST(test_millipede);
  RUN_TEST(test_frames);
#endif
  return UNITY_END();
}
