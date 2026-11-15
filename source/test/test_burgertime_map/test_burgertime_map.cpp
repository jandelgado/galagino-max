#include <stddef.h>
#include <stdio.h>
#include <string.h>
#include <unity.h>

// Burger Time and Bump'n'Jump with their plain RAM and ROM served by the
// 6502 memory map: each game must do exactly what it did with its own
// address compare chains. RAM, both CPUs, sound registers and latches hash
// to the values recorded with the old handlers, in attract and with coin,
// start, stick and fire input. ROM headers come from romconv; without them
// the tests are skipped. burgertime.cpp is in deps_burgertime.cpp: both
// machines define the same file-static helpers.
#if __has_include("../../src/machines/burgertime/burgertime_rom_main.h") && \
    __has_include("../../src/machines/bnj/bnj_rom_main.h")
#define HAVE_ROM 1
#define ENABLE_BURGERTIME
#define ENABLE_BNJ
#include "../../src/emulation/lzma/LzmaDec.c"
#include "../../src/emulation/arena.cpp"
#include "../../src/emulation/blit.cpp"
#include "../../src/cpus/z80/Z80.c"  // machineBase::reset
#include "../../src/cpus/m6502/m6502.c"
#define private public
#define protected public
#include "../../src/machines/bnj/bnj.cpp"
#undef private
#undef protected
#endif

void setUp(void) {}
void tearDown(void) {}

#ifdef HAVE_ROM
static Input input;
static unsigned short frame_buffer[256 * 8];
static sprite_S sprites[128];
static unsigned char memory[RAMSIZE];
static burgertime *machine;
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
template <class M> static void boot(const ArenaPlan *plan) {
  static bool arena = false;
  if (!arena) {
    Arena::init();
    arena = true;
  }
  delete machine;
  machine = nullptr;
  Arena::reset();  // as the menu does between games
  Arena::reserve(plan);
  machine = new M();
  machine->init(&input, frame_buffer, sprites, memory);
  machine->reset();
  machine->start();
  machine->start();
}

// RAM, CPU registers, sound registers and latches after `frames` frames
template <class M> static uint32_t run(const char *name, const ArenaPlan *plan, int frames, bool play) {
  boot<M>(plan);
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

  burgertime *m = machine;
  uint32_t h = hashCpu(2166136261u, m->cpu_main);
  h = hashCpu(h, m->cpu_audio);
  h = hash(h, memory, sizeof(memory));
  h = hash(h, m->palette, sizeof(m->palette));
  h = hash(h, m->soundregs, sizeof(m->soundregs));
  h = hash(h, m->bnj_scroll, sizeof(m->bnj_scroll));
  h = hash(h, m->ay_port, sizeof(m->ay_port));
  const uint32_t state[] = {m->flip_screen, m->sound_latch, m->audio_nmi_enable,
                            m->coin_prev,   m->vblank_bit,  m->cpu7_had_written};
  h = hash(h, state, sizeof(state));
  printf("%s %d frames%s: hash 0x%08x, started %d\n", name, frames, play ? " play" : "", h,
         m->game_started);
  TEST_ASSERT_TRUE(m->game_started);
  return h;
}

static void test_burgertime(void) {
  const ArenaPlan *plan = &burgertime_arena_plan;
  const uint32_t attract = run<burgertime>("burgertime", plan, 6000, false);
  const uint32_t attract2 = run<burgertime>("burgertime", plan, 12000, false);
  const uint32_t play = run<burgertime>("burgertime", plan, 12000, true);
  TEST_ASSERT_EQUAL_HEX32(0xe43428ee, attract);
  TEST_ASSERT_EQUAL_HEX32(0xb75e4bf1, attract2);
  TEST_ASSERT_EQUAL_HEX32(0xd4b42811, play);
}

static void test_bnj(void) {
  const ArenaPlan *plan = &bnj_arena_plan;
  const uint32_t attract = run<bnj>("bnj", plan, 6000, false);
  const uint32_t attract2 = run<bnj>("bnj", plan, 12000, false);
  const uint32_t play = run<bnj>("bnj", plan, 12000, true);
  TEST_ASSERT_EQUAL_HEX32(0x67806f13, attract);
  TEST_ASSERT_EQUAL_HEX32(0x3e053d9d, attract2);
  TEST_ASSERT_EQUAL_HEX32(0x448bf680, play);
}

#include "../frame_trace.h"

// rendered frames, recorded before the cells
static void test_frames(void) {
  boot<burgertime>(&burgertime_arena_plan);
  checkFrames("burgertime", machine, frame_buffer, keys, 0x1d8b8078);
  boot<bnj>(&bnj_arena_plan);
  checkFrames("bnj", machine, frame_buffer, keys, 0x2f5b9fd6);
}
#endif

int main(int, char **) {
  UNITY_BEGIN();
#ifdef HAVE_ROM
  RUN_TEST(test_burgertime);
  RUN_TEST(test_bnj);
  RUN_TEST(test_frames);
#endif
  return UNITY_END();
}
