#include <stdio.h>
#include <string.h>
#include <unity.h>

// Zaxxon and Super Zaxxon with its plain ROM and RAM served by the shared memory map
// (mappedZ80): each game must do exactly what it did with its own address
// compare chains. RAM, CPU and sound registers hash to the values recorded
// with the old handlers, in attract and with coin, start, stick and fire
// input. ROM headers come from romconv; without them the tests are skipped.
#if __has_include("../../src/machines/zaxxon/zaxxon_rom_main.h") && \
    __has_include("../../src/machines/szaxxon/szaxxon_rom_ops.h")
#define HAVE_ROM 1
#define ENABLE_ZAXXON
#define ENABLE_SZAXXON
#include "../../src/emulation/lzma/LzmaDec.c"
#include "../../src/emulation/arena.cpp"
#include "../../src/emulation/blit.cpp"
#include "../../src/cpus/z80/Z80.c"
#include "../../src/machines/zaxxon/zaxxon_sound.cpp"
#define private public
#define protected public
#include "../../src/machines/mappedZ80.cpp"
#include "../../src/machines/zaxxon/zaxxon.cpp"
#include "../../src/machines/szaxxon/szaxxon.cpp"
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

static void test_zaxxon(void) {
  check<zaxxon>("zaxxon", &zaxxon_arena_plan, 6000, false, 0xc4623a6d);
  check<zaxxon>("zaxxon", &zaxxon_arena_plan, 12000, true, 0xb0100c3e);
}

static void test_szaxxon(void) {
  check<szaxxon>("szaxxon", &szaxxon_arena_plan, 6000, false, 0x8c71cb63);
  check<szaxxon>("szaxxon", &szaxxon_arena_plan, 12000, true, 0xbed621ca);
}

// One strip of a sprite as the per-pixel code before blit drew it:
// MAME's copies 256 earlier on both axes (find_minimum_x/y wrap negative
// positions into 0-255), the dst_x copy only where the first is off screen.
static void refSprite(const sprite_S &spr, short row, const uint32_t *cells,
                      const uint16_t *colors, uint16_t *out) {
  static const int16_t WRAP[2] = {0, -256};
  const int16_t band_start = (row - 2) * 8;
  for (uint8_t w = 0; w < 2; w++) {
    const int16_t y0 = (int16_t)spr.y + WRAP[w];
    for (int16_t ox = 0; ox < 32; ox++) {
      if (y0 + ox < band_start || y0 + ox >= band_start + 8) {
        continue;
      }
      const uint8_t sub_x = spr.flip_x ? 31 - ox : ox;
      for (uint8_t oy = 0; oy < 32; oy++) {
        int16_t dst_x = -1;
        for (uint8_t v = 0; v < 2 && dst_x < 0; v++) {
          const int16_t d = 239 - ((int16_t)spr.x + WRAP[v] + oy);
          dst_x = d >= 0 && d < 224 ? d : -1;
        }
        const uint8_t c = spr.flip_y ? oy : 31 - oy;
        const uint8_t pen = (cells[sub_x * 4 + c / 8] >> (4 * (c % 8))) & 15;
        if (dst_x >= 0 && pen) {
          out[(y0 + ox - band_start) * 224 + dst_x] = colors[pen];
        }
      }
    }
  }
}

// sprites at and across both wrap edges, every flip, against the reference
static void test_sprite_wrap(void) {
  static const uint8_t POS[] = {0, 16, 200, 220, 225, 240, 245, 250, 255};
  static uint16_t expect[224 * 8];
  zaxxon *m = boot<zaxxon>(&zaxxon_arena_plan);
  uint8_t code = 0;
  while (m->sprite_blank[code]) {
    code++;
  }

  int drawn = 0;
  for (uint8_t x : POS) {
    for (uint8_t y : POS) {
      for (uint8_t flip = 0; flip < 4; flip++) {
        sprite_S &spr = m->sprite[0];
        spr.x = x;
        spr.y = y;
        spr.code = code;
        spr.color = 3;
        spr.flip_x = flip & 1;
        spr.flip_y = flip >> 1;
        for (short row = 2; row < 34; row++) {
          memset(frame_buffer, 0, 224 * 8 * 2);
          memset(expect, 0, sizeof(expect));
          m->blit_sprite(row, 0);
          refSprite(spr, row, m->zaxxon_spritetiles[code], m->zaxxon_palette.data() + 3 * 8,
                    expect);
          TEST_ASSERT_EQUAL_MEMORY(expect, frame_buffer, sizeof(expect));
          for (uint16_t i = 0; i < 224 * 8; i++) {
            drawn += expect[i] != 0;
          }
        }
      }
    }
  }
  TEST_ASSERT_TRUE(drawn > 0);
}

#include "../frame_trace.h"

// rendered frames, recorded before the cells
static void test_frames(void) {
  boot<zaxxon>(&zaxxon_arena_plan);
  checkFrames("zaxxon", machine, frame_buffer, keys, 0x8f07e1df);
  boot<szaxxon>(&szaxxon_arena_plan);
  checkFrames("szaxxon", machine, frame_buffer, keys, 0xf92e0f1e);
}

#ifdef LED_PIN
#include "../led_trace.h"

// LED colors per frame and menu colors, recorded before the LED helpers
static void test_leds(void) {
  boot<zaxxon>(&zaxxon_arena_plan);
  checkLeds("zaxxon", machine, keys, zaxxon::MENU_LEDS, 0x42b24cb4, 0xbf61dd61);
}
#endif
#endif

int main(int, char **) {
  UNITY_BEGIN();
#ifdef HAVE_ROM
  RUN_TEST(test_zaxxon);
  RUN_TEST(test_szaxxon);
  RUN_TEST(test_frames);
  RUN_TEST(test_sprite_wrap);
#ifdef LED_PIN
  RUN_TEST(test_leds);
#endif
#endif
  return UNITY_END();
}
