#include <stdio.h>
#include <string.h>
#include <unity.h>

// Cosmic Avenger with its plain ROM and RAM served by the shared memory map
// (mappedZ80): each game must do exactly what it did with its own address
// compare chains. RAM, CPU and sound registers hash to the values recorded
// with the old handlers, in attract and with coin, start, stick and fire
// input. ROM headers come from romconv; without them the tests are skipped.
#if __has_include("../../src/machines/cavenger/cavenger_rom.h")
#define HAVE_ROM 1
#define ENABLE_CAVENGER
#include "../../src/emulation/lzma/LzmaDec.c"
#include "../../src/emulation/arena.cpp"
#include "../../src/cpus/z80/Z80.c"
#include "../../src/emulation/sn76489.cpp"
#include "../../src/emulation/blit.cpp"
#define private public
#define protected public
#include "../../src/machines/mappedZ80.cpp"
#include "../../src/machines/cavenger/cavenger.cpp"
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
static machineBase *machine;
static unsigned int keys;
static const int CPUS = 1;

unsigned int Input::buttons_get(void) { return keys; }
bool Input::demoSoundsOff(void) { return false; }
#ifdef MAP_PROBE
static uint32_t probe[CPUS][3][64];
#define PROBE(k) probe[machine->current_cpu % CPUS][k][a >> 10]++
#elif defined(MAP_SHARE)
static uint64_t shareTotal, shareMapped;
static void tally(int k, unsigned short a) {
  const Z80Map *m = ((mappedZ80 *)machine)->z80Map;
  shareTotal++;
  shareMapped += (k == 0 ? m->fetchPage(a) != 0 : k == 1 ? m->readPage(a) != 0 : m->writePage(a) != 0);
}
#define PROBE(k) tally(k, a)
#else
#define PROBE(k)
#endif
extern "C" {
unsigned char OpZ80_INL(unsigned short a) { PROBE(0); return machine->opZ80(a); }
unsigned char OpPrefixZ80_INL(unsigned short a) { PROBE(1); return machine->opPrefixZ80(a); }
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
template <class M> static M *boot(const ArenaPlan *plan) {
  static bool arena = false;
  if (!arena) {
    Arena::init();
    arena = true;
  }
  delete machine;
  machine = nullptr;
  Arena::reset();  // as the menu does between games
  if (plan) {
    Arena::reserve(plan);
  }
  M *m = new M();
  machine = m;
  machine->init(&input, frame_buffer, sprites, memory);
  machine->reset();
  machine->start();
  machine->start();
  return m;
}

// RAM, sound registers and CPU registers after `frames` frames
template <class M> static uint32_t run(const ArenaPlan *plan, int frames, bool play) {
  M *m = boot<M>(plan);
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
  for (int c = 0; c < CPUS; c++) {
    h = hash(h, &machine->cpu[c], offsetof(Z80, R) + 1);
  }
  h = hash(h, memory, sizeof(memory));
  h = hash(h, &m->sn, sizeof(m->sn));
  const uint8_t state[] = {m->vblank_active, m->coin_prev};
  h = hash(h, state, sizeof(state));
  (void)m;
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
  for (int c = 0; c < CPUS; c++) {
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
#ifdef MAP_SHARE
  printf("share %s%s: %.1f %%\n", name, play ? " play" : "", 100.0 * shareMapped / shareTotal);
  shareTotal = shareMapped = 0;
#endif
  TEST_ASSERT_EQUAL_HEX32(expect, h);
  TEST_ASSERT_TRUE(machine->game_started);
#endif
}

static void test_cavenger(void) {
  check<cavenger>("cavenger", nullptr, 6000, false, 0x6cd3f098);
  check<cavenger>("cavenger", nullptr, 12000, true, 0x73eade7b);
}

#include "../frame_trace.h"

// Sprite blocks 0x80..0x380 (MAME draw order), entries up to the first zero
// byte 0: byte 0 enable 0x80, big 0x40, flip x 0x20, flip y 0x10, y low
// nibble; 1 code; 2 color, code bit 8 (0x10); 3 native x.
#ifdef FRAME_RECORD
static int edges[4], flips[4], sizes[2], bit8;
static void tally(const cavenger::VideoState &v) {
  for (int offs = 0x380; offs >= 0x80; offs -= 0x40) {
    for (int i = 0; i < 0x40 && v.sprites[offs + i]; i += 4) {
      const uint8_t *s = &v.sprites[offs + i];
      if (!(s[0] & 0x80)) {
        continue;
      }
      const bool big = s[0] & 0x40;
      const int size = big ? 16 : 8, x = s[3], y = ((offs >> 2) | (s[0] & 0x0f)) - (big ? 8 : 0);
      edges[0] += x < 8;
      edges[1] += x + size > 248;
      edges[2] += y < 32;
      edges[3] += y + size > 224;
      flips[(s[0] >> 4) & 3]++;
      sizes[big]++;
      bit8 += (s[2] & 0x10) != 0;
    }
  }
}
static void printTally(const char *name) {
  printf("%s: sprites over left %d right %d top %d bottom %d, flips %d %d %d %d, small %d big %d, "
         "code bit 8 %d\n", name, edges[0], edges[1], edges[2], edges[3], flips[0], flips[1],
         flips[2], flips[3], sizes[0], sizes[1], bit8);
  memset(edges, 0, sizeof(edges));
  memset(flips, 0, sizeof(flips));
  memset(sizes, 0, sizeof(sizes));
  bit8 = 0;
}
#else
static void tally(const cavenger::VideoState &) {}
static void printTally(const char *) {}
#endif

static void natural(machineBase *m, int n) {
  if (n > 0) {
    tally(((cavenger *)m)->vblank.data);
  }
}

// After boot: cycles the flip bits of every listed sprite, and puts three
// entries at the start of blocks 0x80 (top edge) and 0x380 (bottom edge),
// big and small, x over the left / right edge and inside, all flips, code
// bit 8 and colors 0..15. Periods coprime.
static void forceVideo(machineBase *m, int n) {
  if (n < 20) {
    return;
  }
  cavenger::VideoState &v = ((cavenger *)m)->vblank.data;
  for (int offs = 0x80; offs <= 0x380; offs += 0x40) {
    for (int i = 0; i < 0x40 && v.sprites[offs + i]; i += 4) {
      uint8_t &b = v.sprites[offs + i];
      b = (uint8_t)((b & ~0x30) | (((i / 4 + n) & 3) << 4));
    }
  }
  static const uint8_t X[7] = {0, 250, 4, 236, 100, 244, 2};
  static const int BLOCKS[2] = {0x80, 0x380};
  for (int b = 0; b < 2; b++) {
    for (int k = 0; k < 3; k++) {
      uint8_t *e = v.sprites + BLOCKS[b] + 4 * k;
      const int j = n + 3 * k + b;
      e[0] = (uint8_t)(0x80 | ((j % 3) ? 0x40 : 0) | ((j & 3) << 4) | ((n * 5 + k) & 0x0f));
      e[1] = (uint8_t)(n * 13 + k * 61);
      e[2] = (uint8_t)((j * 7) & 0x1f);
      e[3] = X[j % 7];
    }
  }
  tally(v);
}

// rendered frames, recorded before the shared blit code
static const uint32_t FRAMES_HASH = 0x6900242f, FORCED_HASH = 0x47168523;

static void test_frames(void) {
  boot<cavenger>(nullptr);
  checkFrames("cavenger", machine, frame_buffer, keys, FRAMES_HASH, natural);
  printTally("cavenger");
  boot<cavenger>(nullptr);
  checkFrames("cavenger forced", machine, frame_buffer, keys, FORCED_HASH, forceVideo);
  printTally("cavenger forced");
}

#ifdef LED_PIN
#include "../led_trace.h"

// LED colors per frame and menu colors, recorded before the LED helpers
static void test_leds(void) {
  boot<cavenger>(nullptr);
  checkLeds("cavenger", machine, keys, cavenger::MENU_LEDS, 0x5d4e2379, 0x3213cd32);
}
#endif
#endif

int main(int, char **) {
  UNITY_BEGIN();
#ifdef HAVE_ROM
  RUN_TEST(test_cavenger);
  RUN_TEST(test_frames);
#ifdef LED_PIN
  RUN_TEST(test_leds);
#endif
#endif
  return UNITY_END();
}
