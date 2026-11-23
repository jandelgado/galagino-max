#include <stdio.h>
#include <string.h>
#include <unity.h>

// Bubble Bobble with its plain ROM and RAM served by the shared memory map
// (mappedZ80): each game must do exactly what it did with its own address
// compare chains. RAM, CPU and sound registers hash to the values recorded
// with the old handlers, in attract and with coin, start, stick and fire
// input. ROM headers come from romconv; without them the tests are skipped.
#if __has_include("../../src/machines/bublbobl/bublbobl_main_rom.h")
#define HAVE_ROM 1
#define ENABLE_BUBLBOBL
#include "../../src/emulation/lzma/LzmaDec.c"
#include "../../src/emulation/arena.cpp"
#include "../../src/cpus/z80/Z80.c"
#include "../../src/cpus/m6502/m6502.c"
#include "../../src/emulation/sid.cpp"
#include "../../src/emulation/sidplayer.cpp"
#include "../../src/emulation/blit.cpp"
#define private public
#define protected public
#include "../../src/machines/mappedZ80.cpp"
#include "../../src/machines/bublbobl/bublbobl.cpp"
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
static const int CPUS = 2;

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
  const uint8_t state[] = {m->ctrl, m->sreset, m->irq_pending[0], m->irq_pending[1], m->ic43_a,
                           m->ic43_b, m->music_subtune, (uint8_t)m->music_request,
                           (uint8_t)(m->music_request >> 8), m->reset_request.load()};
  h = hash(h, state, sizeof(state));
  h = hash(h, &m->rng, sizeof(m->rng));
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

static void test_bublbobl(void) {
  check<bublbobl>("bublbobl", &bublbobl_arena_plan, 6000, false, 0xf7c4de57);
  check<bublbobl>("bublbobl", &bublbobl_arena_plan, 12000, true, 0x6677b3ce);
}

#include "../frame_trace.h"

#ifdef FRAME_RECORD
// coverage of the objects rendered next, printed while recording: tiles over
// the native edges (x 0 / 256), the CROP edges (x 8 / 248), the visible top
// and bottom lines (16 / 240) and the 256 line wrap, per flip combination
// (attribute xor stored flip); banks and object types
static int edges[7], flips[4], banks[16], types[8];
static void tally(bublbobl *m) {
  m->prepare_frame();
  for (uint8_t i = 0; i < m->obj_count; i++) {
    const bublbobl::Obj &o = m->objs[i];
    banks[o.bank]++;
    types[o.type]++;
    for (uint8_t yc = 0; yc < 32; yc++) {
      const uint8_t e = m->prom[o.type * 16 + yc / 2];
      if (e & PROM_SKIP) {
        continue;
      }
      const int x0 = object_x(o.pos, m->first_new[o.type], yc);
      const uint8_t y = (uint8_t)(o.sy + yc * 8);
      for (uint8_t xc = 0; xc < 2; xc++) {
        const uint16_t goffs = o.gfx_offs + xc * 0x40 + (yc & 7) * 2 + (e & PROM_ROW_OFS) * 0x10;
        const uint8_t a = m->memory[goffs + 1];
        const uint16_t code = m->memory[goffs] + 256 * (a & 3) + 1024 * o.bank;
        if (code >= bublbobl::TILE_CODES || !m->tile_map[code]) {
          continue;
        }
        const uint16_t t = m->tile_map[code];
        const int x = x0 + xc * 8;
        if (x <= -8 || x >= 256) {
          continue;
        }
        flips[((a & 0x40) != 0) != ((t & BUBLBOBL_TILE_FLIPX) != 0) |
              (((a & 0x80) != 0) != ((t & BUBLBOBL_TILE_FLIPY) != 0)) << 1]++;
        edges[0] += x < 0;
        edges[1] += x > 248;
        edges[2] += x > 0 && x < 8;
        edges[3] += x > 240 && x < 248;
        edges[4] += y > 8 && y < 16;
        edges[5] += y > 232 && y < 240;
        edges[6] += y > 248;
      }
    }
  }
}
static void printTally(const char *name) {
  printf("%s: tiles over x 0 %d, 256 %d, 8 %d, 248 %d, line 16 %d, 240 %d, wrap %d; flips %d %d %d %d; "
         "banks", name, edges[0], edges[1], edges[2], edges[3], edges[4], edges[5], edges[6],
         flips[0], flips[1], flips[2], flips[3]);
  for (int i = 0; i < 16; i++) {
    printf(" %d", banks[i]);
  }
  printf("; types");
  for (int i = 0; i < 8; i++) {
    printf(" %d", types[i]);
  }
  printf("\n");
  memset(edges, 0, sizeof(edges));
  memset(flips, 0, sizeof(flips));
  memset(banks, 0, sizeof(banks));
  memset(types, 0, sizeof(types));
}
#else
static void tally(bublbobl *) {}
static void printTally(const char *) {}
#endif

static void natural(machineBase *m, int) {
  tally((bublbobl *)m);
}

// Objects: 4 bytes, 0 = -native y, 1 gfx number (type in bits 5-7), 2 x,
// 3 attr (bank bits 0-3, bit 6 = x - 256). After boot this run moves the
// first 6 non-empty objects over the native and CROP edges (x 0 / 8 / 248 /
// 256), the visible top and bottom lines and the 256 line wrap, and cycles
// their bank through all 16 (12-15 are past the tile codes). Periods coprime.
static void forceVideo(machineBase *m, int n) {
  if (n < 20) {
    return;
  }
  bublbobl *b = (bublbobl *)m;
  bublbobl::VideoState &v = b->vblank.data;
  static const uint8_t Y[7] = {12, 236, 4, 120, 250, 228, 60};
  static const uint8_t X[5] = {250, 4, 244, 100, 252};
  static const uint8_t HI[3] = {0x40, 0, 0};
  int k = 0;
  for (int offs = 0; offs < bublbobl::OBJ_SIZE && k < 6; offs += 4) {
    uint8_t *o = v.obj + offs;
    if (!(o[0] | o[1] | o[2] | o[3])) {
      continue;
    }
    const int j = n + 2 * k;
    o[0] = (uint8_t)-Y[j % 7];
    o[2] = X[j % 5];
    o[3] = (uint8_t)((o[3] & ~0x4f) | HI[j % 3] | (k == 5 ? n & 0x0f : o[3] & 0x0f));
    k++;
  }
  tally(b);
}

// rendered frames, recorded before the shared blit code. The output column
// mapping is a build variant: test_bublbobl_crop and test_bublbobl_border
// include this file with BUBLBOBL_CROP / BUBLBOBL_SCALE_BORDER.
#if defined(BUBLBOBL_CROP)
static const uint32_t FRAMES_HASH = 0xb7ab1ee9, FORCED_HASH = 0x1c866baa;
#elif defined(BUBLBOBL_SCALE_BORDER)
static const uint32_t FRAMES_HASH = 0x2f8a3062, FORCED_HASH = 0xec1b5d6c;
#else
static const uint32_t FRAMES_HASH = 0xe3e3a0b0, FORCED_HASH = 0x1835c71a;
#endif

static void test_frames(void) {
  boot<bublbobl>(&bublbobl_arena_plan);
  checkFrames("bublbobl", machine, frame_buffer, keys, FRAMES_HASH, natural);
  printTally("bublbobl");
  boot<bublbobl>(&bublbobl_arena_plan);
  checkFrames("bublbobl forced", machine, frame_buffer, keys, FORCED_HASH, forceVideo);
  printTally("bublbobl forced");
}

#endif

int main(int, char **) {
  UNITY_BEGIN();
#ifdef HAVE_ROM
#ifndef FRAMES_ONLY  // variant builds: frames only
  RUN_TEST(test_bublbobl);
#endif
  RUN_TEST(test_frames);
#endif
  return UNITY_END();
}
