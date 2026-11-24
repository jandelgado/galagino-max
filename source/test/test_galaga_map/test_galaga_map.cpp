#include <stdio.h>
#include <string.h>
#include <unity.h>

// Galaga with the ROM of its three CPUs and their shared RAM served by the
// memory map (mappedZ80): the game must do exactly what it did with its own
// address compare chain. RAM and the three CPUs hash to the values recorded
// with the old handlers, in attract and with coin, start, stick and fire
// input. ROM headers come from romconv; without them the test is skipped.
#if __has_include("../../src/machines/galaga/galaga_rom1.h")
#define HAVE_ROM 1
#define ENABLE_GALAGA
#include "../../src/emulation/lzma/LzmaDec.c"
#include "../../src/emulation/arena.cpp"
#include "../../src/emulation/blit.cpp"
#include "../../src/cpus/z80/Z80.c"
#include "../../src/emulation/namco_wsg.cpp"
#include "../../src/cpus/mb88xx/mb88xx.cpp"
#include "../../src/emulation/namco54.cpp"
#include "../../src/machines/namco54/namco54_program.cpp"
#include "../../src/machines/tileaddr.cpp"
#define private public
#define protected public
#include "../../src/machines/mappedZ80.cpp"
#include "../../src/machines/galaga/galaga.cpp"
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

static void test_galaga(void) {
  check<galaga>("galaga", 6000, false, 0xaa56c007);
  check<galaga>("galaga", 12000, true, 0x2c2e2695);
}

#include "../frame_trace.h"

// rendered frames, recorded before the shared blit code, re-recorded with
// the 1 px sprite column fix, MAME sprite order, code mask and parts
static void test_frames(void) {
  boot<galaga>();
  checkFrames("galaga", machine, frame_buffer, keys, 0x18678cb6);
}

// MAME galaga_state::draw_sprites: sy = ((256 - posram[0] + 1) & 0xff) - 32.
// ROT90 over 224 lines: MAME line y is our column 223 - y, so a sprite's
// left column (MAME line sy + 15) is posram[0] - 17. Measured against MAME
// snapshots (21 frames, sprite pixels match only with this offset).
static void test_sprite_x(void) {
  boot<galaga>();
  for (int idx = 0; idx < 64; idx++) {
    memory[0x1b81 + 2 * idx] = 2;  // hidden
  }
  static const uint8_t POS[] = {17, 100, 200, 240};
  for (unsigned p = 0; p < sizeof(POS); p++) {
    memory[0x0b80] = 0x10;  // code < 128, single size
    memory[0x1b80] = 0;
    memory[0x1b81] = 0;
    memory[0x1380] = POS[p];
    memory[0x1381] = 100;
    machine->prepare_frame();
    TEST_ASSERT_EQUAL_INT(1, machine->active_sprites);
    TEST_ASSERT_EQUAL_INT(POS[p] - 17, machine->sprite[0].x);
  }
}

// hide all sprites, then show sprite `idx` with `code` and `flags` at
// posram 100/100
static void showSprite(int idx, uint8_t code, uint8_t flags) {
  if (idx == 0) {
    for (int i = 0; i < 64; i++) {
      memory[0x1b81 + 2 * i] = 2;
    }
  }
  memory[0x0b80 + 2 * idx] = code;
  memory[0x1b80 + 2 * idx] = flags;
  memory[0x1b81 + 2 * idx] = 0;
  memory[0x1380 + 2 * idx] = 100;
  memory[0x1381 + 2 * idx] = 100;
}

// MAME draws sprite 0 first and sprite 63 last, so 63 is on top. We drew
// in reverse: overlapping sprites showed the wrong one (galaga attract,
// 8 of 42 frames differed from MAME snapshots).
static void test_sprite_order(void) {
  boot<galaga>();
  showSprite(0, 0x10, 0);
  showSprite(63, 0x20, 0);
  machine->prepare_frame();
  TEST_ASSERT_EQUAL_INT(2, machine->active_sprites);
  TEST_ASSERT_EQUAL_INT(0x10, machine->sprite[0].code);
  TEST_ASSERT_EQUAL_INT(0x20, machine->sprite[1].code);
}

// MAME draws code & 0x7f. We skipped codes >= 0x80 (boot screen RAM
// garbage; during play only at position 0, off screen).
static void test_sprite_code_mask(void) {
  boot<galaga>();
  showSprite(0, 0x90, 0);
  machine->prepare_frame();
  TEST_ASSERT_EQUAL_INT(1, machine->active_sprites);
  TEST_ASSERT_EQUAL_INT(0x10, machine->sprite[0].code);
}

// code of the listed sprite part at x/y, -1 if none
static int partAt(int x, int y) {
  for (int s = 0; s < machine->active_sprites; s++) {
    if (machine->sprite[s].x == x && machine->sprite[s].y == y) {
      return machine->sprite[s].code;
    }
  }
  return -1;
}

// Doubled sprites as MAME: part code + gfx_offs[y ^ sizey*flipy]
// [x ^ sizex*flipx], MAME y (flag 0x08) runs along our x right to left,
// MAME x (flag 0x04) along our y. We drew +3 instead of +1 for 0x04
// alone and ignored flip for the parts.
static void test_sprite_parts(void) {
  static const int X = 100 - 17, Y = 100 - 40;  // posram 100/100

  boot<galaga>();
  showSprite(0, 0x10, 0x04);
  machine->prepare_frame();
  TEST_ASSERT_EQUAL_INT(2, machine->active_sprites);
  TEST_ASSERT_EQUAL_INT(0x10, partAt(X, Y));
  TEST_ASSERT_EQUAL_INT(0x11, partAt(X, Y + 16));

  showSprite(0, 0x10, 0x0f);  // 2 x 2, flipped both ways
  machine->prepare_frame();
  TEST_ASSERT_EQUAL_INT(4, machine->active_sprites);
  TEST_ASSERT_EQUAL_INT(0x13, partAt(X + 16, Y));
  TEST_ASSERT_EQUAL_INT(0x12, partAt(X + 16, Y + 16));
  TEST_ASSERT_EQUAL_INT(0x11, partAt(X, Y));
  TEST_ASSERT_EQUAL_INT(0x10, partAt(X, Y + 16));
}

// MAME wraps the doubled sprite's line before splitting it into parts:
// at posram 255 its first part is visible at the left edge.
static void test_sprite_wrap(void) {
  boot<galaga>();
  showSprite(0, 0x10, 0x08);
  memory[0x1380] = 255;
  machine->prepare_frame();
  TEST_ASSERT_EQUAL_INT(1, machine->active_sprites);
  TEST_ASSERT_EQUAL_INT(-2, machine->sprite[0].x);
  TEST_ASSERT_EQUAL_INT(0x10, machine->sprite[0].code);
}

#ifdef LED_PIN
#include "../led_trace.h"

// LED colors per frame and menu colors, recorded before the LED helpers
static void test_leds(void) {
  boot<galaga>();
  checkLeds("galaga", machine, keys, galaga::MENU_LEDS, 0xf02b9eb5, 0x35da4292);
}
#endif
#endif

int main(int, char **) {
  UNITY_BEGIN();
#ifdef HAVE_ROM
  RUN_TEST(test_galaga);
  RUN_TEST(test_frames);
  RUN_TEST(test_sprite_x);
  RUN_TEST(test_sprite_order);
  RUN_TEST(test_sprite_code_mask);
  RUN_TEST(test_sprite_parts);
  RUN_TEST(test_sprite_wrap);
#ifdef LED_PIN
  RUN_TEST(test_leds);
#endif
#endif
  return UNITY_END();
}
