#include <stdio.h>
#include <string.h>
#include <unity.h>

// Star Force and Baluba-louk with their ROM and whole RAM pages served by
// the shared memory map (mappedZ80): each game must do exactly what it did
// with its own address compare chains. RAM and both CPUs hash to the values
// recorded with the old handlers, in attract and with coin, start and
// stick input. ROM headers come from romconv; without them the tests are
// skipped.
#if __has_include("../../src/machines/starforce/starforce_main_cpu_rom.h") && \
    __has_include("../../src/machines/baluba/baluba_main_cpu_rom.h")
#define HAVE_ROM 1
#define ENABLE_STARFORCE
#define ENABLE_BALUBA
#include "../../src/emulation/lzma/LzmaDec.c"
#include "../../src/emulation/arena.cpp"
#include "../../src/cpus/z80/Z80.c"
#include "../../src/emulation/sn76489.cpp"
#include "../../src/machines/tileaddr.cpp"
#define private public
#define protected public
#include "../../src/machines/mappedZ80.cpp"
#include "../../src/machines/starforce/starforce.cpp"
#include "../../src/machines/baluba/baluba.cpp"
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
static machineBase *machine;
static unsigned int keys;

unsigned int Input::buttons_get(void) { return keys; }
bool Input::demoSoundsOff(void) { return false; }
#ifdef MAP_PROBE
static uint32_t probe[2][3][64];
#define PROBE(k) probe[machine->current_cpu][k][a >> 10]++
#else
#define PROBE(k)
#endif
extern "C" {
unsigned char OpZ80_INL(unsigned short a) { PROBE(0); return machine->opZ80(a); }
unsigned char OpPrefixZ80_INL(unsigned short a) { PROBE(0); return machine->opPrefixZ80(a); }
unsigned char RdZ80(unsigned short a) { PROBE(1); return machine->rdZ80(a); }
void WrZ80(unsigned short a, unsigned char v) { PROBE(2); machine->wrZ80(a, v); }
unsigned char InZ80(unsigned short p) { return machine->inZ80(p); }
void OutZ80(unsigned short p, unsigned char v) { machine->outZ80(p, v); }
void PatchZ80(Z80 *) {}
word LoopZ80(Z80 *) { return INT_NONE; }
}

// FNV-1a
static uint32_t hash(uint32_t h, const void *p, uint32_t n) {
  const uint8_t *b = (const uint8_t *)p;
  for (uint32_t i = 0; i < n; i++) {
    h = (h ^ b[i]) * 16777619u;
  }
  return h;
}

// the machine's lifecycle as emulation_start() runs it; `plan`: the game's
// Arena blocks, as the menu reserves them before it creates the machine
template <class M> static void boot(const ArenaPlan *plan) {
  static bool arena = false;
  if (!arena) {
    Arena::init();
    arena = true;
  }
  delete machine;
  Arena::reset();
  Arena::reserve(plan);
  machine = new M();
  machine->init(&input, frame_buffer, sprites, memory);
  machine->reset();
  machine->start();
  machine->start();
}

// RAM of both CPUs, sound registers and CPU registers after `frames` frames
template <class M> static uint32_t run(const ArenaPlan *plan, int frames, bool play) {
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

  uint32_t h = 2166136261u;
  for (int c = 0; c < 2; c++) {
    h = hash(h, &machine->cpu[c], offsetof(Z80, R) + 1);
  }
  h = hash(h, memory, sizeof(memory));
  return hash(h, machine->soundregs, sizeof(machine->soundregs));
}

template <class M>
static void check(const char *name, const ArenaPlan *plan, int frames, bool play, uint32_t expect) {
#ifdef MAP_PROBE
  memset(probe, 0, sizeof(probe));
#endif
  const uint32_t h = run<M>(plan, frames, play);
  printf("%s %d frames%s: hash 0x%08x, started %d\n", name, frames, play ? " play" : "", h,
         machine->game_started);
#ifdef MAP_PROBE
  for (int c = 0; c < 2; c++) {
    for (int k = 0; k < 3; k++) {
      printf("probe %s cpu %d kind %d:", name, c, k);
      for (int p = 0; p < 64; p++) {
        if (probe[c][k][p]) {
          printf(" %04x=%u", p << 10, probe[c][k][p]);
        }
      }
      printf("\n");
    }
  }
#else
  TEST_ASSERT_EQUAL_HEX32(expect, h);
  TEST_ASSERT_TRUE(machine->game_started);
#endif
}

static void test_starforce(void) {
  check<starforce>("starforce", &starforce_arena_plan, 6000, false, 0xf2fd4d4d);
  check<starforce>("starforce", &starforce_arena_plan, 12000, true, 0xbb5362e1);
}

static void test_baluba(void) {
  check<baluba>("baluba", &baluba_arena_plan, 6000, false, 0xbe8152f9);
  check<baluba>("baluba", &baluba_arena_plan, 12000, true, 0x3c844285);
}

#ifdef LED_PIN
#include "../led_trace.h"

// LED colors per frame and menu colors, recorded before the LED helpers
static void test_leds(void) {
  boot<starforce>(&starforce_arena_plan);
  checkLeds("starforce", machine, keys, starforce::MENU_LEDS, 0x796a4929, 0xdb965402);
  boot<baluba>(&baluba_arena_plan);
  checkLeds("baluba", machine, keys, baluba::MENU_LEDS, 0x1e998d4d, 0x6419af4e);
}
#endif
#endif

int main(int, char **) {
  UNITY_BEGIN();
#ifdef HAVE_ROM
  RUN_TEST(test_starforce);
  RUN_TEST(test_baluba);
#ifdef LED_PIN
  RUN_TEST(test_leds);
#endif
#endif
  return UNITY_END();
}
