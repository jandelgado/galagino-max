#include <stdio.h>
#include <string.h>
#include <unity.h>

// Pac-Man with its RAM and ROM served by the shared memory map (mappedZ80):
// the game must do exactly what it did with its own address compare chain.
// RAM and CPU hash to the values recorded with the old handlers, in attract
// and with a coin, a start and stick input. ROM headers come from romconv;
// without them the tests are skipped.
#if __has_include("../../src/machines/pacman/pacman_rom.h")
#define HAVE_ROM 1
#define ENABLE_PACMAN
#if __has_include("../../src/machines/mspacman/mspacman_pacrom.h") && \
    __has_include("../../src/machines/theglob/theglob_rom.h") && \
    __has_include("../../src/machines/pengo/pengo_rom.h")
#define HAVE_FAMILY 1
#define ENABLE_MSPACMAN
#define ENABLE_THEGLOB
#define ENABLE_PENGO
#endif
#include "../../src/emulation/lzma/LzmaDec.c"
#include "../../src/emulation/arena.cpp"
#include "../../src/cpus/z80/Z80.c"
#include "../../src/machines/tileaddr.cpp"
#include "../../src/emulation/namco_wsg.cpp"
#define private public
#define protected public
#ifndef PACMAN_REFERENCE  // reference run: pacman.cpp before the map
#include "../../src/machines/mappedZ80.cpp"
#endif
#include "../../src/machines/pacman/pacman.cpp"
#ifdef HAVE_FAMILY
// mspacman.cpp includes pacman_rom.h again (no include guard, own TU in the firmware)
#define pacman_rom_packed mspacman_copy_of_pacman_rom_packed
#define pacman_rom_blob mspacman_copy_of_pacman_rom_blob
#include "../../src/machines/mspacman/mspacman.cpp"
#undef pacman_rom_packed
#undef pacman_rom_blob
#include "../../src/machines/theglob/theglob.cpp"
#include "../../src/machines/pengo/pengo.cpp"
#endif
#undef private
#undef protected
#endif

void setUp(void) {}
void tearDown(void) {}

#ifdef HAVE_ROM
static Input input;
static unsigned short frame_buffer[224 * 8];
static sprite_S sprites[128];
static unsigned char memory[RAMSIZE];
static machineBase *machine;
static unsigned int keys;

unsigned int Input::buttons_get(void) { return keys; }
bool Input::demoSoundsOff(void) { return false; }
extern "C" {
unsigned char OpZ80_INL(unsigned short a) { return machine->opZ80(a); }
unsigned char OpPrefixZ80_INL(unsigned short a) { return machine->opPrefixZ80(a); }
unsigned char RdZ80(unsigned short a) { return machine->rdZ80(a); }
void WrZ80(unsigned short a, unsigned char v) { machine->wrZ80(a, v); }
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

// RAM, sound registers and CPU after `frames` frames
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
    }
    machine->run_frame();
  }
  keys = 0;

  const Z80 &z = machine->cpu[0];  // the family has one CPU
  uint32_t h = hash(2166136261u, &z, offsetof(Z80, R) + 1);
  h = hash(h, memory, 0x1100);  // RAM 0x4000-0x4fff, sprite RAM 2 at 0x5060
  return hash(h, machine->soundregs, sizeof(machine->soundregs));
}

template <class M> static void check(const char *name, int frames, bool play, uint32_t expect) {
  const uint32_t h = run<M>(frames, play);
  printf("%s %d frames%s: hash 0x%08x, started %d\n", name, frames, play ? " play" : "", h,
         machine->game_started);
#ifndef PACMAN_REFERENCE  // the reference run only prints
  TEST_ASSERT_EQUAL_HEX32(expect, h);
  TEST_ASSERT_TRUE(machine->game_started);
#endif
}

static void test_pacman(void) {
  check<pacman>("pacman", 600, false, 0x98a72663);
  check<pacman>("pacman", 6000, false, 0x7d90a406);
  check<pacman>("pacman", 3000, true, 0x8c1a70dd);
  check<pacman>("pacman", 12000, true, 0xbc9b817a);
}

// The subclasses keep their own handlers and must not notice the base
// class's map (Ms. Pac-Man crashed when prefixed opcodes came from it).
#ifdef HAVE_FAMILY
static void test_mspacman(void) {
  check<mspacman>("mspacman", 6000, false, 0xe0b0ea86);
  check<mspacman>("mspacman", 12000, true, 0xbe07b86d);
}

static void test_theglob(void) {
  check<theglob>("theglob", 6000, false, 0x3f63bd69);
  check<theglob>("theglob", 12000, true, 0x566a1e4f);
}

static void test_pengo(void) {
  check<pengo>("pengo", 6000, false, 0xc32dec34);
  check<pengo>("pengo", 12000, true, 0xa068a7eb);
}
#endif
#endif

int main(int, char **) {
  UNITY_BEGIN();
#ifdef HAVE_ROM
  RUN_TEST(test_pacman);
#ifdef HAVE_FAMILY
  RUN_TEST(test_mspacman);
  RUN_TEST(test_theglob);
  RUN_TEST(test_pengo);
#endif
#endif
  return UNITY_END();
}
