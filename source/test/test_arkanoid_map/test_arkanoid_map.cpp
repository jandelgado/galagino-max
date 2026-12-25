#include <stdio.h>
#include <string.h>
#include <unity.h>

// Arkanoid (bootleg) with its plain ROM and RAM served by the shared memory map
// (mappedZ80): each game must do exactly what it did with its own address
// compare chains. RAM, CPU and sound registers hash to the values recorded
// with the old handlers, in attract and with coin, start, stick and fire
// input. ROM headers come from romconv; without them the tests are skipped.
#if __has_include("../../src/machines/arkanoid/arkanoid_rom.h")
#define HAVE_ROM 1
#define ENABLE_ARKANOID
#include "../../src/emulation/lzma/LzmaDec.c"
#include "../../src/emulation/arena.cpp"
#include "../../src/cpus/z80/Z80.c"
#include "../../src/emulation/ay8910.cpp"
#include "../../src/emulation/blit.cpp"
#define private public
#define protected public
#include "../../src/machines/mappedZ80.cpp"
#include "../../src/machines/arkanoid/arkanoid.cpp"
#include "../ay_state.h"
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
  h = hash(h, &m->ctrl, sizeof(m->ctrl));
  h = hash(h, &m->ay_addr, sizeof(m->ay_addr));
  h = hash(h, &m->irq_pending, sizeof(m->irq_pending));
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

static void test_arkanoid(void) {
  check<arkanoid>("arkanoid", nullptr, 6000, false, 0xfe95331e);
  check<arkanoid>("arkanoid", nullptr, 12000, true, 0x81757ed1);
}

#include "../frame_trace.h"

static const int WIDTH = arkanoid::WIDTH;

#ifdef FRAME_RECORD
// coverage of the sprite chars drawn (the latched state rendered next), printed while
// recording: chars crossing the panel edges (columns 0 / 224), the bottom
// line (native X 256), a strip edge, and the gfx / palette banks seen
static int edges[4], banks[4];
static void tally(const arkanoid::VideoState &v) {
  for (int s = 0; s < SPRITES; s++) {
    const uint8_t *sp = &v.sprites[4 * s];
    for (int half = 0; half < 2; half++) {
      const int col = sp[1] - 16 + 8 * (1 - half);   // panel column of pixel 0
      edges[0] += col < 0 && col > -8;
      edges[1] += col < WIDTH && col + 8 > WIDTH;
    }
    edges[2] += sp[0] + 8 > 256;
    edges[3] += (sp[0] & 7) != 0;
  }
  banks[(v.ctrl >> 5) & 3]++;
}
static void printTally(const char *name) {
  printf("%s: sprite chars edges left %d right %d, sprites bottom %d strip %d, frames per "
         "gfx/pal bank %d %d %d %d\n", name, edges[0], edges[1], edges[2], edges[3], banks[0],
         banks[1], banks[2], banks[3]);
  memset(edges, 0, sizeof(edges));
  memset(banks, 0, sizeof(banks));
}
#else
static void tally(const arkanoid::VideoState &) {}
static void printTally(const char *) {}
#endif

static void natural(machineBase *m, int n) {
  if (n > 0) {
    tally(((arkanoid *)m)->vblank.data);
  }
}

// Sprites: 4 bytes, 0 native X, 1 248 - native Y (panel column + 16 of
// the right char), 2 color (bits 3-7) + code msb (bits 0-1), 3 code. After
// boot this run moves sprites 0-5 over the panel edges (columns 0 / 224,
// byte 1 = 4 / 12 / 230 / 236), the bottom line (native X 250 / 253) and
// strip edges, cycles their code and color, and the gfx / palette bank
// bits of d008. Periods coprime. Arkanoid has no tile or sprite flip.
static void forceVideo(machineBase *m, int n) {
  if (n < 20) {
    return;
  }
  arkanoid::VideoState &v = ((arkanoid *)m)->vblank.data;
  static const uint8_t Y[7] = {4, 230, 12, 120, 236, 2, 200};
  static const uint8_t X[5] = {250, 13, 100, 253, 0};
  for (int i = 0; i < 6; i++) {
    uint8_t *s = v.sprites + 4 * i;
    const int k = n + 2 * i;
    s[0] = X[k % 5];
    s[1] = Y[k % 7];
    s[2] = (uint8_t)(((n * 5 + i) & 0x1f) << 3 | ((n + i) & 3));
    s[3] = (uint8_t)(n * 13 + i * 61);
  }
  v.ctrl = (uint8_t)((v.ctrl & ~0x60) | ((n / 3) & 3) << 5);
  for (int i = 0; i < 64; i++) {   // color and code msb of tiles spread over the map
    v.vram[(2 * (n * 7 + i * 9)) % 0x800] ^= (uint8_t)(i << 3 | (n & 7));
  }
  tally(v);
}

// rendered frames, recorded before the shared blit code
static const uint32_t FRAMES_HASH = 0x61919942, FORCED_HASH = 0xbfdda7a1;

static void test_frames(void) {
  boot<arkanoid>(nullptr);
  checkFrames("arkanoid", machine, frame_buffer, keys, FRAMES_HASH, natural);
  printTally("arkanoid");
  boot<arkanoid>(nullptr);
  checkFrames("arkanoid forced", machine, frame_buffer, keys, FORCED_HASH, forceVideo);
  printTally("arkanoid forced");
}

#ifdef LED_PIN
#include "../led_trace.h"

// LED colors per frame and menu colors, recorded before the LED helpers
static void test_leds(void) {
  boot<arkanoid>(nullptr);
  checkLeds("arkanoid", machine, keys, arkanoid::MENU_LEDS, 0x742195fd, 0x0ff08cdf);
}
#endif
#endif

int main(int, char **) {
  UNITY_BEGIN();
#ifdef HAVE_ROM
  RUN_TEST(test_arkanoid);
  RUN_TEST(test_frames);
#ifdef LED_PIN
  RUN_TEST(test_leds);
#endif
#endif
  return UNITY_END();
}
