#include <stdio.h>
#include <string.h>
#include <unity.h>

// Dig Dug with the ROM of its three CPUs and their shared RAM served by the
// memory map (mappedZ80): the game must do exactly what it did with its own
// address compare chain. RAM and the three CPUs hash to the values recorded
// with the old handlers, in attract and with coin, start, stick and fire
// input. ROM headers come from romconv; without them the test is skipped.
#if __has_include("../../src/machines/digdug/digdug_rom1.h")
#define HAVE_ROM 1
#define ENABLE_DIGDUG
#include "../../src/emulation/lzma/LzmaDec.c"
#include "../../src/emulation/arena.cpp"
#include "../../src/emulation/blit.cpp"
#include "../../src/cpus/z80/Z80.c"
#include "../../src/emulation/namco_wsg.cpp"
#include "../../src/machines/tileaddr.cpp"
#define private public
#define protected public
#include "../../src/machines/mappedZ80.cpp"
#include "../../src/machines/digdug/digdug.cpp"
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
static uint32_t probe[3][3][64];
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

// the machine's lifecycle as emulation_start() runs it
template <class M> static void boot(void) {
  static bool arena = false;
  if (!arena) {
    Arena::init();
    arena = true;
  }
  delete machine;
  Arena::reset();  // as the menu does between games
  machine = new M();
  machine->init(&input, frame_buffer, sprites, memory);
  machine->reset();
  machine->start();
  machine->start();
}

// RAM, sound registers and the three CPUs after `frames` frames
template <class M> static uint32_t run(int frames, bool play) {
  boot<M>();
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
  for (int c = 0; c < 3; c++) {
    h = hash(h, &machine->cpu[c], offsetof(Z80, R) + 1);
  }
  h = hash(h, memory, sizeof(memory));
  return hash(h, machine->soundregs, sizeof(machine->soundregs));
}

template <class M> static void check(const char *name, int frames, bool play, uint32_t expect) {
#ifdef MAP_PROBE
  memset(probe, 0, sizeof(probe));
#endif
  const uint32_t h = run<M>(frames, play);
  printf("%s %d frames%s: hash 0x%08x, started %d\n", name, frames, play ? " play" : "", h,
         machine->game_started);
#ifdef MAP_PROBE
  for (int c = 0; c < 3; c++) {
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

static void test_digdug(void) {
  check<digdug>("digdug", 6000, false, 0x3c31b2a2);
  check<digdug>("digdug", 12000, true, 0x9c67cbb3);
}

#include "../frame_trace.h"

// The game never flips a sprite in x and y at once, nor sets the latch's
// fg color mode (bit 2) or hides the playfield (bit 3): this run forces
// them, every flip combination on every sprite, including the ones off the
// left and right edge.
static void forceFlips(machineBase *m, int n) {
  for (int idx = 0; idx < 64; idx++) {
    memory[0x1b80 + 2 * idx] = (memory[0x1b80 + 2 * idx] & ~3) | (n & 3);
  }
  digdug *d = (digdug *)m;
  d->digdug_video_latch = (d->digdug_video_latch & ~0x0c) | (n & 0x0c);
}

// rendered frames, recorded before the shared blit code
static void test_frames(void) {
  boot<digdug>();
  checkFrames("digdug", machine, frame_buffer, keys, 0xc42ba0de);
  boot<digdug>();
  checkFrames("digdug forced", machine, frame_buffer, keys, 0xdeeac5b3, forceFlips);
}

// Parts of a 2x2 sprite (code bit 7) for every flip, as MAME's
// digdug_state::draw_sprites: MAME part (mx, my) gets code
// gfx_offs[my ^ flipy][mx ^ flipx] (flpram bit 0 = flipx, bit 1 = flipy);
// upright, MAME y runs against our x (my = 1 - px) and MAME x along our y
// (mx = py). The second case has the part at x < -16 culled; flpram bits
// 2-7 must not double a sprite. The frame hashes never reach these: the
// game flips no 2x2 sprite, and the forced run stays on "RAM 4L".
static void test_sprite_parts(void) {
  static const int gfx_offs[2][2] = {{0, 1}, {2, 3}};
  boot<digdug>();
  for (int flip = 0; flip < 4; flip++) {
    for (int left = 0; left < 2; left++) {
      for (int idx = 0; idx < 64; idx++) memory[0x1b81 + 2 * idx] = 2;  // hidden
      memory[0x0b80] = 0x81;                   // size, code 1: parts 0x84-0x87
      memory[0x0b81] = 0;
      memory[0x1b80] = 0xfc | flip;            // bits 2-7 ignored
      memory[0x1b81] = 0;
      memory[0x1380] = left ? 0 : 100;         // x = 84, or -16 (culled)
      memory[0x1381] = 139;                    // y = 100
      memory[0x0b82] = 0x01;                   // single, flpram bit 3 set
      memory[0x1b82] = 0x08;
      memory[0x1b83] = 0;
      memory[0x1382] = 50;
      memory[0x1383] = 139;
      machine->prepare_frame();
      const short x0 = left ? -16 : 84;
      TEST_ASSERT_EQUAL(left ? 3 : 5, machine->active_sprites);
      for (int s = 0; s < machine->active_sprites - 1; s++) {
        const sprite_S &spr = machine->sprite[s];
        const int px = (spr.x - x0) / 16, py = (spr.y - 100) / 16;
        const int expect = 0x84 + gfx_offs[(1 - px) ^ (flip >> 1)][py ^ (flip & 1)];
        TEST_ASSERT_EQUAL(expect, spr.code);
        TEST_ASSERT_EQUAL(flip, spr.flags & 3);
      }
      const sprite_S &one = machine->sprite[machine->active_sprites - 1];
      TEST_ASSERT_EQUAL(0x01, one.code);
      TEST_ASSERT_EQUAL(34, one.x);
    }
  }
}

#ifdef LED_PIN
#include "../led_trace.h"

// LED colors per frame and menu colors, recorded before the LED helpers
static void test_leds(void) {
  boot<digdug>();
  checkLeds("digdug", machine, keys, digdug::MENU_LEDS, 0x6f0a1f8d, 0x526d54b4);
}
#endif
#endif

int main(int, char **) {
  UNITY_BEGIN();
#ifdef HAVE_ROM
  RUN_TEST(test_digdug);
  RUN_TEST(test_frames);
  RUN_TEST(test_sprite_parts);
#ifdef LED_PIN
  RUN_TEST(test_leds);
#endif
#endif
  return UNITY_END();
}
