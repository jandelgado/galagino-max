#include <stdio.h>
#include <string.h>
#include <unity.h>

// Solomon's Key (main and audio Z80) with its plain ROM and RAM served by the shared memory map
// (mappedZ80): each game must do exactly what it did with its own address
// compare chains. RAM, CPU and sound registers hash to the values recorded
// with the old handlers, in attract and with coin, start, stick and fire
// input. ROM headers come from romconv; without them the tests are skipped.
#if __has_include("../../src/machines/solomon/solomon_main_rom.h")
#define HAVE_ROM 1
#define ENABLE_SOLOMON
#include "../../src/emulation/lzma/LzmaDec.c"
#include "../../src/emulation/arena.cpp"
#include "../../src/emulation/blit.cpp"
#include "../../src/cpus/z80/Z80.c"
#include "../../src/emulation/ay8910.cpp"
#define private public
#define protected public
#include "../../src/machines/mappedZ80.cpp"
#include "../../src/machines/solomon/solomon.cpp"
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
  h = hash(h, m->ay_address, sizeof(m->ay_address));
  h = hash(h, &m->nmi_mask, sizeof(m->nmi_mask));
  h = hash(h, &m->audio_irq, sizeof(m->audio_irq));
  h = hash(h, &m->audio_nmi, sizeof(m->audio_nmi));
  h = hash(h, &m->sound_latch, sizeof(m->sound_latch));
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

static void test_solomon(void) {
  check<solomon>("solomon", &solomon_arena_plan, 6000, false, 0xa6b4f45b);
  check<solomon>("solomon", &solomon_arena_plan, 12000, true, 0xd2c20383);
}

#include "../frame_trace.h"

// rendered frames, recorded before the cells / blit change. The output
// column mapping is a build variant: test_solomon_scale and
// test_solomon_scroll include this file with SOLOMON_SCALE / SOLOMON_SCROLL.
#if defined(SOLOMON_SCALE)
static const uint32_t FRAMES_HASH = 0x7ead6e85;
#elif defined(SOLOMON_SCROLL)
static const uint32_t FRAMES_HASH = 0x2dec617a;
#else
static const uint32_t FRAMES_HASH = 0xdfb42405;
#endif

// booted up to the title, so the coin and start of checkFrames reach the game
static void bootTitle(void) {
  static const int BOOT = 1800;
  boot<solomon>(&solomon_arena_plan);
  for (int f = 0; f < BOOT; f++) {
    machine->run_frame();
  }
}

static void test_frames(void) {
  bootTitle();
  checkFrames("solomon", machine, frame_buffer, keys, FRAMES_HASH);
}

// bg tile and sprite y flips, which the frames above never reach
static void forceFlips(machineBase *m, int) {
  ((solomon *)m)->vblank.publish([](solomon::VideoState &s) {
    for (int i = 0; i < VIS_TILES; i++) {
      s.bg_color[i] ^= 0x08;
    }
    for (int o = 0; o < SPRITE_BYTES; o += 4) {
      s.spr[o + 1] ^= 0x80;
    }
  });
}

static void test_frames_flip(void) {
  bootTitle();
  checkFrames("solomon flip", machine, frame_buffer, keys, 0xbbab315f, forceFlips);
}

#ifdef LED_PIN
#include "../led_trace.h"

// LED colors per frame and menu colors, recorded before the LED helpers
static void test_leds(void) {
  boot<solomon>(&solomon_arena_plan);
  checkLeds("solomon", machine, keys, solomon::MENU_LEDS, 0xa418c217, 0xcc39b9ec);
}
#endif

static void test_audio_range(void) {
  solomon *m = boot<solomon>(&solomon_arena_plan);
  checkAudioRange(m, m->ay);
}
#endif

int main(int, char **) {
  UNITY_BEGIN();
#ifdef HAVE_ROM
#ifndef FRAMES_ONLY  // variant builds: frames only
  RUN_TEST(test_solomon);
  RUN_TEST(test_audio_range);
  RUN_TEST(test_frames_flip);
#endif
  RUN_TEST(test_frames);
#ifdef LED_PIN
  RUN_TEST(test_leds);
#endif
#endif
  return UNITY_END();
}
