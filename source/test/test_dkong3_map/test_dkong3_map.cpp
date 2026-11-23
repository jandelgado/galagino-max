#include <stdio.h>
#include <string.h>
#include <unity.h>

// Donkey Kong 3 with its plain ROM and RAM served by the shared memory map
// (mappedZ80): each game must do exactly what it did with its own address
// compare chains. RAM, CPU and sound registers hash to the values recorded
// with the old handlers, in attract and with coin, start, stick and fire
// input. ROM headers come from romconv; without them the tests are skipped.
#if __has_include("../../src/machines/dkong3/dkong3_rom.h")
#define HAVE_ROM 1
#define ENABLE_DKONG3
#include "../../src/emulation/lzma/LzmaDec.c"
#include "../../src/emulation/arena.cpp"
#include "../../src/cpus/z80/Z80.c"
#include "../../src/cpus/m6502/m6502.c"
#include "../../src/emulation/blit.cpp"
#include "../../src/machines/tileaddr.cpp"
#define private public
#define protected public
#include "../../src/machines/mappedZ80.cpp"
#include "../../src/machines/dkong3/dkong3.cpp"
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
  for (int c = 0; c < 2; c++) {
    const m6502_t &p = m->snd_cpu[c];
    const uint32_t regs[] = {p.pc, p.a, p.x, p.y, p.sp, p.p, p.irq, p.nmi};
    h = hash(h, regs, sizeof(regs));
  }
  h = hash(h, m->snd_ram, sizeof(m->snd_ram));
  h = hash(h, m->sound_latch, sizeof(m->sound_latch));
  const uint32_t state[] = {m->gfx_bank, m->flip_screen, m->palette_bank, m->coin_latch, m->coin_prev};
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

static void test_dkong3(void) {
  check<dkong3>("dkong3", nullptr, 6000, false, 0x343b5f5a);
  check<dkong3>("dkong3", nullptr, 12000, true, 0x06af425f);
}

#include "../frame_trace.h"

// Sprite RAM: 4 bytes per sprite at 0x1000 (DMA copy of 0x900), x =
// 231 - byte 0 (byte 0 = 0: off), y = 200 - byte 3, both mirrored by
// flip_screen. The game sets flip_screen in every recorded frame: sprites
// then never cross the top edge (y >= 8) and the bottom never (y <= 263),
// the right edge twice, the left never, flip y rarely. After boot this run
// cycles the flip bits of every sprite and flip_screen, and moves sprite 0
// over the left, right and top edges (top only without flip_screen).
static void forceDkong3(machineBase *m, int n) {
  if (n < 20) {
    return;
  }
  dkong3 *d = (dkong3 *)m;
  for (int idx = 1; idx < 92; idx++) {
    uint8_t *b = d->sprite_ram + 4 * idx;
    if (b[0]) {
      const int f = (idx + n) & 3;
      b[1] = (uint8_t)((b[1] & 0x7f) | (f & 1) << 7);
      b[2] = (uint8_t)((b[2] & 0x7f) | (f & 2) << 6);
    }
  }
  d->flip_screen = (uint8_t)((n >> 3) & 1);
  static const uint8_t X[4] = {10, 240, 128, 20}, Y[4] = {205, 100, 197, 30};
  uint8_t *b = d->sprite_ram;
  b[0] = X[n & 3];
  b[1] = (uint8_t)(((n >> 2) & 1) << 7 | ((n * 5) & 0x7f));
  b[2] = (uint8_t)(((n >> 3) & 2) << 6 | (n & 1) << 6 | (n & 0x3f));
  b[3] = Y[(n >> 1) & 3];
}

// Sprites 92-127 (the game uses them in play, never in the recorded
// frames): after boot this run puts sprite 100 on the screen, codes and
// colors cycled. 0x8b3a83f6 (= no sprite 100) before the fix that draws them
static void forceHigh(machineBase *m, int n) {
  if (n < 20) {
    return;
  }
  uint8_t *b = ((dkong3 *)m)->sprite_ram + 4 * 100;
  b[0] = (uint8_t)(40 + (n * 7) % 160);
  b[1] = (uint8_t)(n * 5);
  b[2] = (uint8_t)(n * 9);
  b[3] = (uint8_t)(20 + (n * 11) % 200);
}

// rendered frames, recorded before the shared blit code: 0xdcae9aa9, forced
// 0xf17d388f on the old render code and after the blit conversion (see the
// commits of the MAME fixes for each fix's hash)
static void test_frames(void) {
  boot<dkong3>(nullptr);
  checkFrames("dkong3", machine, frame_buffer, keys, 0x8b3a83f6);
  boot<dkong3>(nullptr);
  checkFrames("dkong3 forced", machine, frame_buffer, keys, 0x6e09baaf, forceDkong3);
  boot<dkong3>(nullptr);
  checkFrames("dkong3 high", machine, frame_buffer, keys, 0x75bfcf95, forceHigh);
}

#ifdef LED_PIN
#include "../led_trace.h"

// LED colors per frame and menu colors, recorded before the LED helpers
static void test_leds(void) {
  boot<dkong3>(nullptr);
  checkLeds("dkong3", machine, keys, dkong3::MENU_LEDS, 0x784f1a83, 0xcc9aa65e);
}
#endif
#endif

int main(int, char **) {
  UNITY_BEGIN();
#ifdef HAVE_ROM
  RUN_TEST(test_dkong3);
  RUN_TEST(test_frames);
#ifdef LED_PIN
  RUN_TEST(test_leds);
#endif
#endif
  return UNITY_END();
}
