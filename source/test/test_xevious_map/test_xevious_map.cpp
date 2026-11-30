#include <stdio.h>
#include <string.h>
#include <unity.h>

// Xevious and Super Xevious with the ROM of their three CPUs and the
// tile RAM pages served by the memory map (mappedZ80): each game must do
// exactly what it did with its own address compare chain. RAM and the three
// CPUs hash to the values recorded with the old handlers, in attract and
// with coin, start, stick and fire input. ROM headers come from romconv;
// without them the tests are skipped.
#if __has_include("../../src/machines/xevious/xevious_rom_cpu1.h") && \
    __has_include("../../src/machines/sxevious/sxevious_rom_cpu1.h")
#define HAVE_ROM 1
#define ENABLE_XEVIOUS
#define ENABLE_SXEVIOUS
#include "../../src/emulation/lzma/LzmaDec.c"
#include "../../src/emulation/arena.cpp"
#include "../../src/cpus/z80/Z80.c"
#include "../../src/emulation/namco_wsg.cpp"
#include "../../src/cpus/mb88xx/mb88xx.cpp"
#include "../../src/emulation/namco54.cpp"
#include "../../src/emulation/blit.cpp"
#include "../../src/machines/namco54/namco54_program.cpp"
#include "../../src/machines/tileaddr.cpp"
#define private public
#define protected public
#include "../../src/machines/mappedZ80.cpp"
#include "../../src/machines/xevious/xevious.cpp"
#include "../../src/machines/sxevious/sxevious.cpp"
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

static void test_xevious(void) {
  check<xevious>("xevious", 6000, false, 0x67718703);
  check<xevious>("xevious", 12000, true, 0x0406cfca);
}

static void test_sxevious(void) {
  check<sxevious>("sxevious", 6000, false, 0x7295e501);
  check<sxevious>("sxevious", 12000, true, 0xe346edf6);
}

#include "../frame_trace.h"

// The recorded frames have sprites over every edge (left 66, right 51,
// top 54, bottom 2 parts), few flipped ones (flip x 14, y 33, both 1 of
// 1204) and no double size sprite; bg rows start inside a tile, fg rows
// and both layers' columns never.

// Forced sprites, after boot: every sprite gets flip bits and sizes
// cycled independently, sprite 0 moves over the left, right, top and
// bottom edge with its own flip and size.
static void forceSprites(machineBase *m, int n) {
  if (n < 20) {
    return;
  }
  xevious *x = (xevious *)m;
  x->vblank.publish([n](xevious::VideoState &v) {
    for (int offs = 2; offs < 0x80; offs += 2) {
      const int i = offs >> 1;
      v.sr2[offs] = (uint8_t)((v.sr2[offs] & ~0x0f) | ((i + n) & 3) << 2 | ((i + n / 4) & 3));
    }
    // panel x = sr1[0] - 15, panel y = sr1[1] - 40 + 256 * (sr2[1] & 1)
    static const uint8_t SX[5] = {5, 235, 120, 100, 60};
    static const uint8_t SY[5] = {120, 160, 30, 64, 100};
    static const uint8_t HI[5] = {0, 0, 0, 1, 0};
    const int p = n % 5;
    v.sr1[0] = SX[p];
    v.sr1[1] = SY[p];
    v.sr2[1] = HI[p];
    v.sr2[0] = (uint8_t)(((n / 5) & 3) << 2 | ((n / 20) & 3) | ((n & 1) << 7));
    v.sr3[0] = (uint8_t)(n * 7);
    v.sr3[1] = (uint8_t)((n * 3) & 0x3f);
  });
}

// Forced tiles, after boot: flip bits of every bg and fg tile cycled,
// bg and fg scroll values that start rows and columns inside a tile.
static void forceTiles(machineBase *m, int n) {
  if (n < 20) {
    return;
  }
  xevious *x = (xevious *)m;
  for (int i = 0; i < 0x800; i++) {
    uint8_t &bg = memory[xevious::RAM_BGCOLOR + i];
    uint8_t &fg = memory[xevious::RAM_FGCOLOR + i];
    bg = (uint8_t)((bg & 0x3f) | ((i + n) & 3) << 6);
    fg = (uint8_t)((fg & 0x3f) | ((i + 3 * n) & 3) << 6);
  }
  x->vblank.publish([n](xevious::VideoState &v) {
    v.bg_scrollx = (unsigned short)((v.bg_scrollx + n * 13) & 0x1ff);
    v.bg_scrolly = (unsigned short)((n * 5) & 0x1ff);
    v.fg_scrollx = (unsigned short)((n * 11) & 0x1ff);
    v.fg_scrolly = (unsigned short)((n * 7) & 0x1ff);
  });
}

// rendered frames, recorded before the shared blit code
static void test_frames(void) {
  boot<xevious>();
  checkFrames("xevious", machine, frame_buffer, keys, 0xa011e9ca);
  boot<xevious>();
  checkFrames("xevious sprites", machine, frame_buffer, keys, 0xb833a479, forceSprites);
  boot<xevious>();
  checkFrames("xevious tiles", machine, frame_buffer, keys, 0x671ebb3a, forceTiles);
  boot<sxevious>();
  checkFrames("sxevious", machine, frame_buffer, keys, 0xee10c9a6);
}
#endif

int main(int, char **) {
  UNITY_BEGIN();
#ifdef HAVE_ROM
  RUN_TEST(test_xevious);
  RUN_TEST(test_sxevious);
  RUN_TEST(test_frames);
#endif
  return UNITY_END();
}
