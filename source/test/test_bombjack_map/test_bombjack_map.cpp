#include <stdio.h>
#include <string.h>
#include <unity.h>

// Bomb Jack with its plain ROM and RAM served by the shared memory map
// (mappedZ80): each game must do exactly what it did with its own address
// compare chains. RAM, CPU and sound registers hash to the values recorded
// with the old handlers, in attract and with coin, start, stick and fire
// input. ROM headers come from romconv; without them the tests are skipped.
#if __has_include("../../src/machines/bombjack/bombjack_rom1.h")
#define HAVE_ROM 1
#define ENABLE_BOMBJACK
#include "../../src/emulation/lzma/LzmaDec.c"
#include "../../src/emulation/arena.cpp"
#include "../../src/cpus/z80/Z80.c"
#include "../../src/emulation/ay8910.cpp"
#include "../../src/emulation/blit.cpp"
#include "../../src/machines/tileaddr.cpp"
#define private public
#define protected public
#include "../../src/machines/mappedZ80.cpp"
#include "../../src/machines/bombjack/bombjack.cpp"
#include "../ay_state.h"
#include "../audio_range.h"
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
  h = hash(h, m->palette, sizeof(m->palette));
  h = hash(h, m->bombjack_palette, sizeof(m->bombjack_palette));
  (void)m;
  uint8_t soundregs[SOUNDREGS_SIZE];
  aySoundregs(m->ay, soundregs, WITH_PORTS);
  return hash(h, soundregs, sizeof(soundregs));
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

static void test_bombjack(void) {
  check<bombjack>("bombjack", &bombjack_arena_plan, 6000, false, 0xa6c81294);
  check<bombjack>("bombjack", &bombjack_arena_plan, 12000, true, 0x7a5ab06b);
}

#include "../frame_trace.h"

static const int BJ_SPR = 0x1800, BJ_LARGE = 0x1880, BJ_CRAM = 0x1400;

#ifdef FRAME_RECORD
// Recording only: flips, sizes and edges of the sprites the hashed frames show
static int statFlip[2][4], statLeft[2], statRight[2], statBottom[2], statBg, statBgFlip;
static void stats(machineBase *m) {
  bombjack *b = (bombjack *)m;
  m->prepare_frame();
  for (int s = 0; s < m->active_sprites; s++) {
    const sprite_S &spr = m->sprite[s];
    const int size = spr.is_32x32 ? 32 : 16;
    statFlip[spr.is_32x32][spr.flags & 3]++;  // bit 0 flip x, bit 1 flip y
    statLeft[spr.is_32x32] += spr.x < 0;
    statRight[spr.is_32x32] += spr.x + size > 224;
    statBottom[spr.is_32x32] += spr.y + size > 256;
  }
  if (b->m_bg_image & 0x10) {
    statBg++;
    const uint8_t *map = b->bg_maps_ptr + (b->m_bg_image & 7) * 0x200;
    for (int k = 0; k < 0x100; k++) statBgFlip += (map[0x100 + k] & 0x80) != 0;
  }
}
static void printStats(const char *name) {
  printf("%s: flips 16 %d %d %d %d, 32 %d %d %d %d, left %d/%d right %d/%d bottom %d/%d, bg frames %d "
         "flipped bg tiles %d\n", name, statFlip[0][0], statFlip[0][1], statFlip[0][2],
         statFlip[0][3], statFlip[1][0], statFlip[1][1], statFlip[1][2], statFlip[1][3],
         statLeft[0], statLeft[1], statRight[0], statRight[1], statBottom[0], statBottom[1],
         statBg, statBgFlip);
  memset(statFlip, 0, sizeof(statFlip));
  memset(statLeft, 0, sizeof(statLeft));
  memset(statRight, 0, sizeof(statRight));
  memset(statBottom, 0, sizeof(statBottom));
  statBg = statBgFlip = 0;
}
#define STATS(m) stats(m)
#else
#define STATS(m)
#define printStats(name)
#endif

static void natural(machineBase *m, int) { STATS(m); }

// Forced sprites, after boot: every used slot gets flip bits and color
// cycled, the 32x32 slot range moves, slot 0 (16x16) and slot 30 (32x32
// when pair 15 is large) cross the left, right and bottom edge with their
// own flips (position and flips uncorrelated).
static void forceSprites(machineBase *m, int n) {
  if (n >= 20) {
    uint8_t *spr = memory + BJ_SPR;
    for (int k = 0; k < 32; k++) {
      uint8_t *s = spr + 4 * k;
      if ((s[0] | s[2] | s[3]) == 0) {
        continue;
      }
      s[1] = (uint8_t)(((k + n) & 3) << 6 | ((k + n / 4) & 15));
    }
    static const uint8_t LARGE[4][2] = {{3, 15}, {15, 9}, {0, 0}, {7, 12}};
    memory[BJ_LARGE] = LARGE[n & 3][0];
    memory[BJ_LARGE + 1] = LARGE[n & 3][1];
    // x = b2 - 16 (32x32: - 17), y = b3, panel line y + 16
    static const uint8_t B2[6] = {8, 230, 120, 3, 236, 100};
    static const uint8_t B3[6] = {60, 120, 248, 244, 250, 140};
    const int p = n % 6;
    for (int e = 0; e < 2; e++) {
      uint8_t *s = spr + 4 * (e ? 30 : 0);
      s[0] = (uint8_t)(n * 7 + e * 13);
      s[1] = (uint8_t)(((n / 6 + e) & 3) << 6 | ((n + e) & 15));
      s[2] = B2[(p + e) % 6];
      s[3] = B3[(p + 2 * e) % 6];
    }
  }
  STATS(m);
}

// Forced 32x32 sprites at the left edge, after boot: slot 30 large at
// x = b2 - 17 for b2 0..3 (15 to 18 columns visible) with flips cycled,
// slot 28 large and empty (all four bytes 0).
static void forceLeft(machineBase *m, int n) {
  if (n >= 20) {
    uint8_t *spr = memory + BJ_SPR;
    memory[BJ_LARGE] = 3;
    memory[BJ_LARGE + 1] = 15;
    spr[4 * 30] = (uint8_t)(n * 3);
    spr[4 * 30 + 1] = (uint8_t)(((n / 4) & 3) << 6 | (n & 15));
    spr[4 * 30 + 2] = (uint8_t)(n & 3);
    spr[4 * 30 + 3] = (uint8_t)(n * 29);
    memset(spr + 4 * 28, 0, 4);
  }
  STATS(m);
}

// Forced tiles, after boot: background shown, its image cycled, flip bit
// and color of every bg tile in the shown image and color and bank of every
// fg tile cycled.
static void forceTiles(machineBase *m, int n) {
  if (n >= 20) {
    bombjack *b = (bombjack *)m;
    b->m_bg_image = (uint8_t)(0x10 | (n & 7));
    uint8_t *map = (uint8_t *)b->bg_maps_ptr + (n & 7) * 0x200;
    for (int k = 0; k < 0x100; k++) {
      map[0x100 + k] = (uint8_t)(((k + n) & 1) << 7 | ((k / 3 + n) & 15));
    }
    for (int k = 0; k < 0x400; k++) {
      uint8_t &c = memory[BJ_CRAM + k];
      c = (uint8_t)((c & 0xe0) | ((k + n) & 0x10) | ((c + k + n) & 15));
    }
  }
  STATS(m);
}

// Rendered frames, recorded before blit. The natural run has flipped bg
// tiles but no sprite over an edge, 16x16 flips none 123, x 0, y 19, xy 1,
// 32x32 unflipped only; the forced runs cover all
// flips of both sizes and the left, right and bottom edge (line 272 clip
// and panel bottom) of both sizes. Re-recorded after each MAME fix, hashes
// before it (natural, sprites, tiles):
// - background at MAME's position: 0x214c82dc 0xdc9aac55 0xaee532e9
// - 16x16 sprites one column left: 0x38b5b40e 0x36628cea 0xd5cdb44e
// - sprite slots in MAME's order: 0x8263c03a 0x0c3164ff 0xd7240186
// - no sprites from slots 0-7: 0x7dd13ec1 0x75a975ab 0x6adaa7c9
// - 32x32 over the left edge, empty slots (run "left" added before it):
//   0x7dd13ec1 0xb7a5a463 0x6adaa7c9, left 0x8c5cf67b
static void test_frames(void) {
  boot<bombjack>(&bombjack_arena_plan);
  checkFrames("bombjack", machine, frame_buffer, keys, 0x7dd13ec1, natural);
  printStats("bombjack");
  boot<bombjack>(&bombjack_arena_plan);
  checkFrames("bombjack sprites", machine, frame_buffer, keys, 0x5be7c0a6, forceSprites);
  printStats("bombjack sprites");
  boot<bombjack>(&bombjack_arena_plan);
  checkFrames("bombjack tiles", machine, frame_buffer, keys, 0x6adaa7c9, forceTiles);
  printStats("bombjack tiles");
  boot<bombjack>(&bombjack_arena_plan);
  checkFrames("bombjack left", machine, frame_buffer, keys, 0x66562e6f, forceLeft);
  printStats("bombjack left");
}

#ifdef LED_PIN
#include "../led_trace.h"

// LED colors per frame and menu colors, recorded before the LED helpers
static void test_leds(void) {
  boot<bombjack>(&bombjack_arena_plan);
  checkLeds("bombjack", machine, keys, bombjack::MENU_LEDS, 0x779333d1, 0xbfef53b6);
}
#endif

static void test_audio_range(void) {
  bombjack *m = boot<bombjack>(&bombjack_arena_plan);
  checkAudioRange(m, m->ay);
}
#endif

int main(int, char **) {
  UNITY_BEGIN();
#ifdef HAVE_ROM
  RUN_TEST(test_bombjack);
  RUN_TEST(test_audio_range);
  RUN_TEST(test_frames);
#ifdef LED_PIN
  RUN_TEST(test_leds);
#endif
#endif
  return UNITY_END();
}
