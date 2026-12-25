#include <stdio.h>
#include <string.h>
#include <unity.h>

// MotoRace USA (main Z80) with its plain ROM and RAM served by the shared memory map
// (mappedZ80): each game must do exactly what it did with its own address
// compare chains. RAM, CPU and sound registers hash to the values recorded
// with the old handlers, in attract and with coin, start, stick and fire
// input. ROM headers come from romconv; without them the tests are skipped.
#if __has_include("../../src/machines/motorace/motorace_rom.h")
#define HAVE_ROM 1
#define ENABLE_MOTORACE
#include "../../src/emulation/lzma/LzmaDec.c"
#include "../../src/emulation/arena.cpp"
#include "../../src/cpus/z80/Z80.c"
#include "../../src/cpus/m6803/m6803.c"
#include "../../src/emulation/ay8910.cpp"
#include "../../src/emulation/blit.cpp"
#define private public
#define protected public
#include "../../src/machines/mappedZ80.cpp"
#include "../../src/machines/motorace/motorace.cpp"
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
  uint8_t ayRegs[SOUNDREGS_SIZE];
  aySoundregs(m->ay, ayRegs, WITH_PORTS);
  h = hash(h, ayRegs, 2 * Ay8910::REG_COUNT);
  h = hash(h, m->ay_addr, sizeof(m->ay_addr));
  h = hash(h, &m->scroll_x_low, sizeof(m->scroll_x_low));
  h = hash(h, &m->scroll_x_high, sizeof(m->scroll_x_high));
  h = hash(h, &m->flipscreen, sizeof(m->flipscreen));
  h = hash(h, &m->sound_cmd, sizeof(m->sound_cmd));
  (void)m;
  uint8_t soundregs[SOUNDREGS_SIZE];
  aySoundregs(m->ay, soundregs, WITHOUT_PORTS);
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

static void test_motorace(void) {
  check<motorace>("motorace", nullptr, 6000, false, 0xac9b2b6f);
  check<motorace>("motorace", nullptr, 12000, true, 0xf61bd305);
}

#include "../frame_trace.h"

#ifdef FRAME_RECORD
// coverage of the latched state rendered next, printed while recording:
// sprites over the view edges (panel x 0 / 176), the top and bottom lines
// (panel lines 24 / 264), per flip combination; tile flip combinations and
// tunnel (color 15) tiles in the scrolling rows; scroll & 7; pan 0 / mid / max
static int edges[4], flips[4], tflips[4], tunnels, aligned[8], pans[3];
static void tally(const motorace::VideoState &v) {
  int pan = v.player - motorace::VIEW_W / 2;
  pan = pan < 0 ? 0 : pan > motorace::MAX_PAN ? motorace::MAX_PAN : pan;
  pans[pan == 0 ? 0 : pan == motorace::MAX_PAN ? 2 : 1]++;
  aligned[v.scroll & 7]++;
  for (int offs = 0; offs < motorace::SPRITE_RAM; offs += 4) {
    const uint8_t *sp = &v.sprites[offs];
    if (sp[0] == 0 && sp[3] == 0) {
      continue;
    }
    const int x = 240 - sp[0] - pan, y = 256 - (((sp[3] + 8) & 0xff) - 8);
    if (x <= -16 || x >= motorace::VIEW_W) {
      continue;
    }
    edges[0] += x < 0;
    edges[1] += x + 16 > motorace::VIEW_W;
    edges[2] += y < 24;
    edges[3] += y + 16 > 264;
    flips[sp[1] >> 6]++;
  }
  for (int row = 0; row < motorace::SCROLL_ROWS; row++) {
    for (int c = 0; c < motorace::WINDOW_COLS; c++) {
      const uint8_t attr = v.tiles[row][2 * c + 1];
      tflips[(attr >> 4) & 3]++;
      tunnels += (attr & 0x0f) == motorace::TUNNEL_COLOR;
    }
  }
}
static void printTally(const char *name) {
  printf("%s: sprites over left %d right %d top %d bottom %d, flips %d %d %d %d; tile flips "
         "%d %d %d %d, tunnel tiles %d; scroll&7", name, edges[0], edges[1], edges[2], edges[3],
         flips[0], flips[1], flips[2], flips[3], tflips[0], tflips[1], tflips[2], tflips[3],
         tunnels);
  for (int i = 0; i < 8; i++) {
    printf(" %d", aligned[i]);
  }
  printf("; pan 0 / mid / max %d %d %d\n", pans[0], pans[1], pans[2]);
  memset(edges, 0, sizeof(edges));
  memset(flips, 0, sizeof(flips));
  memset(tflips, 0, sizeof(tflips));
  memset(aligned, 0, sizeof(aligned));
  memset(pans, 0, sizeof(pans));
  tunnels = 0;
}
#else
static void tally(const motorace::VideoState &) {}
static void printTally(const char *) {}
#endif

static void natural(machineBase *m, int n) {
  if (n > 0) {
    tally(((motorace *)m)->vblank.data);
  }
}

// Sprites: 4 bytes, 0 = 240 - native y (panel x + pan), 1 attr (color bits
// 0-3, flip bits 6 / 7), 2 code, 3 native x (panel line 256 - x). After boot
// this run moves sprites 0-5 over the view edges (panel x 0 / 176), the top
// and bottom lines, cycles code, color and all flip combinations, pans the
// view (player x), and gives tiles of the scrolling rows and the HUD all
// flip combinations and the tunnel color (pens 6, 7 over sprites). Periods
// coprime.
static void forceVideo(machineBase *m, int n) {
  if (n < 20) {
    return;
  }
  motorace::VideoState &v = ((motorace *)m)->vblank.data;
  static const uint8_t Y[7] = {250, 236, 64, 120, 56, 244, 72};
  static const uint8_t X[5] = {2, 240, 100, 252, 236};
  static const uint8_t P[3] = {0, 96, 255};
  for (int i = 0; i < 6; i++) {
    uint8_t *s = v.sprites + 4 * i;
    const int k = n + 2 * i;
    s[0] = Y[k % 7];
    s[1] = (uint8_t)(((n + i) & 3) << 6 | ((n * 5 + i) & 0x0f));
    s[2] = (uint8_t)(n * 13 + i * 61);
    s[3] = X[k % 5];
  }
  v.player = P[n % 3];
  for (int i = 0; i < 96; i++) {  // flip and tunnel color of tiles spread over the map
    const int row = (n * 7 + i * 5) % motorace::MAP_ROWS, c = (n * 3 + i * 11) % motorace::WINDOW_COLS;
    uint8_t &attr = v.tiles[row][2 * c + 1];
    attr = (uint8_t)((attr & 0xc0) | ((n + i) & 3) << 4 | (i & 1 ? motorace::TUNNEL_COLOR : (i >> 1) & 0x0f));
  }
  // every third playfield tile: the tunnel tile with the most pens 6, 7 (any
  // stored layout: counts nibbles), so they cover the sprites
  static int code = -1;
  if (code < 0) {
    const uint32_t (*tiles)[8] = ((motorace *)m)->motorace_tilemap.data();
    int most = -1;
    for (int t = 0; t < 1024; t++) {
      int pens = 0;
      for (int r = 0; r < 8; r++) {
        for (int k = 0; k < 8; k++) {
          pens += ((tiles[t][r] >> (4 * k)) & 7) >= 6;
        }
      }
      if (pens > most && pens < 48) {  // some lower pens too: sprites show between
        most = pens;
        code = t;
      }
    }
  }
  for (int row = 0; row < motorace::SCROLL_ROWS; row++) {
    for (int c = 0; c < motorace::WINDOW_COLS; c++) {
      if ((row + c + n) % 3 == 0) {
        v.tiles[row][2 * c] = (uint8_t)code;
        v.tiles[row][2 * c + 1] = (uint8_t)((code >> 8) << 6 | ((n + row) & 3) << 4 | motorace::TUNNEL_COLOR);
      }
    }
  }
  tally(v);
}

// rendered frames, recorded before the shared blit code
static const uint32_t FRAMES_HASH = 0x3d4dd440, FORCED_HASH = 0xa114ae29;

static void test_frames(void) {
  boot<motorace>(nullptr);
  checkFrames("motorace", machine, frame_buffer, keys, FRAMES_HASH, natural);
  printTally("motorace");
  boot<motorace>(nullptr);
  checkFrames("motorace forced", machine, frame_buffer, keys, FORCED_HASH, forceVideo);
  printTally("motorace forced");
}

#endif

int main(int, char **) {
  UNITY_BEGIN();
#ifdef HAVE_ROM
  RUN_TEST(test_motorace);
  RUN_TEST(test_frames);
#endif
  return UNITY_END();
}
