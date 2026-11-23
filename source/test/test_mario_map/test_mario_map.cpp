#include <stdio.h>
#include <string.h>
#include <unity.h>

// Mario Bros. (main Z80) with its plain ROM and RAM served by the shared memory map
// (mappedZ80): each game must do exactly what it did with its own address
// compare chains. RAM, CPU and sound registers hash to the values recorded
// with the old handlers, in attract and with coin, start, stick and fire
// input. ROM headers come from romconv; without them the tests are skipped.
#if __has_include("../../src/machines/mario/mario_rom_main.h")
#define HAVE_ROM 1
#define ENABLE_MARIO
#define MARIO_Z80_TABLES_INCLUDED
#include "../../src/emulation/lzma/LzmaDec.c"
#include "../../src/emulation/arena.cpp"
#include "../../src/emulation/blit.cpp"
#include "../../src/cpus/z80/Z80.c"
#include "../../src/cpus/i8048/i8048.c"
#define private public
#define protected public
#include "../../src/machines/mappedZ80.cpp"
#include "../../src/machines/mario/mario.cpp"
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
void i8048_port_write(i8048_state_S *s, unsigned char p, unsigned char v) { machine->wrI8048_port(s, p, v); }
unsigned char i8048_port_read(i8048_state_S *s, unsigned char p) { return machine->rdI8048_port(s, p); }
unsigned char i8048_rom_read(i8048_state_S *s, unsigned short a) { return machine->rdI8048_rom(s, a); }
unsigned char i8048_xdm_read(i8048_state_S *s, unsigned char a) { return machine->rdI8048_xdm(s, a); }
void i8048_xdm_write(i8048_state_S *s, unsigned char a, unsigned char v) { machine->wrI8048_xdm(s, a, v); }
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
  h = hash(h, &m->latch, sizeof(m->latch));
  h = hash(h, &m->scroll, sizeof(m->scroll));
  h = hash(h, &m->tune, sizeof(m->tune));
  h = hash(h, &m->p1, sizeof(m->p1));
  h = hash(h, &m->p2, sizeof(m->p2));
  h = hash(h, &m->dac, sizeof(m->dac));
  h = hash(h, &m->skid, sizeof(m->skid));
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

static void test_mario(void) {
  check<mario>("mario", nullptr, 6000, false, 0xff3f69d5);
  check<mario>("mario", nullptr, 12000, true, 0x46f6dd14);
}

#ifdef LED_PIN
#include "../led_trace.h"

// LED colors per frame and menu colors, recorded before the LED helpers
static void test_leds(void) {
  boot<mario>(nullptr);
  checkLeds("mario", machine, keys, mario::MENU_LEDS, 0x529c4939, 0x708d1248);
}
#endif

#include "../frame_trace.h"

#ifdef FRAME_RECORD
// coverage of the sprites drawn (last prepare_frame) and the board flip,
// printed while recording: flips, panel edges crossed in native lines
// 16..239 and the 240 column window at pan
static int flips[2][4], edges[2][4], frames[2];
static void tally(mario *m) {
  const int bf = (m->video.latch >> mario::LATCH_FLIP) & 1;
  frames[bf]++;
  for (int i = 0; i < m->sprite_count; i++) {
    const mario::Sprite &o = m->sprite_list[i];
    if (o.y + 16 <= mario::VIS_TOP || o.y >= 240) {
      continue;
    }
    flips[bf][o.flip & 3]++;
    edges[bf][0] += o.x < m->pan && o.x + 16 > m->pan;
    edges[bf][1] += o.x < m->pan + 240 && o.x + 16 > m->pan + 240;
    edges[bf][2] += o.y < mario::VIS_TOP;
    edges[bf][3] += o.y + 16 > 240;
  }
}
static void printTally(const char *name) {
  for (int bf = 0; bf < 2; bf++) {
    printf("%s board flip %d: %d frames, sprite flips none %d x %d y %d xy %d, "
           "edges left %d right %d top %d bottom %d\n",
           name, bf, frames[bf], flips[bf][0], flips[bf][1], flips[bf][2], flips[bf][3],
           edges[bf][0], edges[bf][1], edges[bf][2], edges[bf][3]);
  }
  memset(flips, 0, sizeof(flips));
  memset(edges, 0, sizeof(edges));
  memset(frames, 0, sizeof(frames));
}
#else
static void tally(mario *) {}
static void printTally(const char *) {}
#endif

static void natural(machineBase *m, int n) {
  if (n > 0) {
    tally((mario *)m);
  }
}

// Sprite list: 4 bytes per entry (byte 0 = 0: off), byte 0 y, byte 1
// flip x / y (bits 7, 6) + color, byte 2 code, byte 3 x. After boot this
// run cycles the flips and colors of every used entry, moves entries 0-3
// over the left, right, top and bottom edges (both board flips: byte 0
// 15 / 239 = y 232 / 8, byte 3 252 / 250 / 3 / 12 = x around 0 and 244),
// toggles the board flip, gfx and palette bank, scrolls the tilemap and
// swings the pan window (player 1 x) between its ends. Position, flips
// and latch bits cycle with coprime periods.
static void forceVideo(machineBase *m, int n) {
  if (n < 20) {
    return;
  }
  mario *mm = (mario *)m;
  tally(mm);
  mario::VideoState &v = mm->vblank.data;
  for (int i = 0; i < mario::SPRITES; i++) {
    uint8_t *s = v.sprites + 4 * i;
    if (s[0]) {
      s[1] = (uint8_t)(((i + n) & 3) << 6 | ((s[1] + n) & 0x0f));
    }
  }

  static const uint8_t Y[5] = {15, 239, 120, 10, 245};
  static const uint8_t X[6] = {252, 12, 128, 3, 250, 6};
  for (int i = 0; i < 4; i++) {
    uint8_t *s = v.sprites + 4 * i;
    s[0] = Y[(n + i) % 5];
    s[1] = (uint8_t)((((n / 5) + i) & 3) << 6 | ((n + i) & 0x0f));
    s[2] = (uint8_t)(n * 13 + i * 61);
    s[3] = X[(n + 2 * i) % 6];
  }

  const uint8_t bits = (uint8_t)((((n / 7) & 1) << mario::LATCH_FLIP) |
                                 (((n / 3) & 1) << mario::LATCH_GFX_BANK) |
                                 (((n / 11) & 1) << mario::LATCH_PAL_BANK));
  v.latch = (uint8_t)((v.latch & ~(1 << mario::LATCH_FLIP | 1 << mario::LATCH_GFX_BANK |
                                   1 << mario::LATCH_PAL_BANK)) | bits);
  v.scroll = (uint8_t)(n * 37);
  v.player1_x = (n / 20) & 1 ? 255 : 0;
}

// rendered frames, recorded before the shared blit code (see the commits
// of the MAME fixes for each fix's hash); test_mario_crop
// and test_mario_scale include this file with MARIO_CROP / MARIO_SCALE
#if defined(MARIO_CROP)
static const uint32_t FRAMES_HASH = 0x287cbd0c, FORCED_HASH = 0x919c80df;
#elif defined(MARIO_SCALE)
static const uint32_t FRAMES_HASH = 0x161783db, FORCED_HASH = 0xb0c3a419;
#else
static const uint32_t FRAMES_HASH = 0x8b22c4de, FORCED_HASH = 0xca994f3a;
#endif

static void test_frames(void) {
  boot<mario>(nullptr);
  checkFrames("mario", machine, frame_buffer, keys, FRAMES_HASH, natural);
  printTally("mario");
  boot<mario>(nullptr);
  checkFrames("mario forced", machine, frame_buffer, keys, FORCED_HASH, forceVideo);
  printTally("mario forced");
}
#endif

int main(int, char **) {
  UNITY_BEGIN();
#ifdef HAVE_ROM
#ifndef FRAMES_ONLY  // variant builds: frames only
  RUN_TEST(test_mario);
#ifdef LED_PIN
  RUN_TEST(test_leds);
#endif
#endif
  RUN_TEST(test_frames);
#endif
  return UNITY_END();
}
