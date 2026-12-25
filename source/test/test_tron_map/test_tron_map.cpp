#include <stdio.h>
#include <string.h>
#include <unity.h>

// Tron and Satan's Hollow with its plain ROM and RAM served by the shared memory map
// (mappedZ80): each game must do exactly what it did with its own address
// compare chains. RAM, CPU and sound registers hash to the values recorded
// with the old handlers, in attract and with coin, start, stick and fire
// input. ROM headers come from romconv; without them the tests are skipped.
#if __has_include("../../src/machines/tron/tron_rom.h") && \
    __has_include("../../src/machines/shollow/shollow_rom.h")
#define HAVE_ROM 1
#define ENABLE_TRON
#define ENABLE_SHOLLOW
#include "../../src/emulation/lzma/LzmaDec.c"
#include "../../src/emulation/arena.cpp"
#include "../../src/emulation/blit.cpp"
#include "../../src/cpus/z80/Z80.c"
#define Z80_TABLES_INCLUDED
#include "../../src/emulation/z80_step.cpp"
#include "../../src/emulation/ay8910.cpp"
#define private public
#define protected public
#include "../../src/machines/mcr/mcr_ssio.cpp"
#include "../../src/machines/mappedZ80.cpp"
#include "../../src/machines/mcr/mcr_board.cpp"
#include "../../src/machines/tron/tron.cpp"
#include "../../src/machines/shollow/shollow.cpp"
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
static tron *machine;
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
  // SSIO by field: it holds ROM and RAM pointers
  const McrSsio &s = m->ssio;
  h = hash(h, s.latches, sizeof(s.latches));
  uint8_t ayRegs[SOUNDREGS_SIZE];
  aySoundregs(s.ay, ayRegs, WITH_PORTS);
  h = hash(h, ayRegs, 2 * Ay8910::REG_COUNT);
  const uint32_t ssio[] = {s.statusByte, s.ayAddr[0], s.ayAddr[1], s.count14024, (uint32_t)s.countCycles,
                           (uint32_t)s.debt, s.irqLine};
  h = hash(h, ssio, sizeof(ssio));
  h = hash(h, &m->ctc, sizeof(m->ctc));
  h = hash(h, m->palette9, sizeof(m->palette9));
  const uint32_t state[] = {m->odd_field, m->last_command, (uint32_t)m->main_debt};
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

static void test_tron(void) {
  check<tron>("tron", nullptr, 6000, false, 0x6d5e1d99);
  check<tron>("tron", nullptr, 12000, true, 0x161135a0);
}

static void test_shollow(void) {
  check<shollow>("shollow", nullptr, 6000, false, 0x56e533bf);
  check<shollow>("shollow", nullptr, 12000, true, 0xf73bfc34);
}

#include "../frame_trace.h"

// rendered frames, recorded before the cells / blit change
static void test_frames_tron(void) {
  boot<tron>(nullptr);
  checkFrames("tron", machine, frame_buffer, keys, 0x1a0165b6);
}

static void test_frames_shollow(void) {
  boot<shollow>(nullptr);
  checkFrames("shollow", machine, frame_buffer, keys, 0x8871bc14);
}

#ifdef LED_PIN
#include "../led_trace.h"

// LED colors per frame and menu colors, recorded before the LED helpers
static void test_leds(void) {
  boot<tron>(nullptr);
  checkLeds("tron", machine, keys, tron::MENU_LEDS, 0xf85f62dd, 0xec2c9511);
  boot<shollow>(nullptr);
  checkLeds("shollow", machine, keys, shollow::MENU_LEDS, 0x2c555135, 0x887f32af);
}
#endif
#endif

int main(int, char **) {
  UNITY_BEGIN();
#ifdef HAVE_ROM
  RUN_TEST(test_tron);
  RUN_TEST(test_shollow);
  RUN_TEST(test_frames_tron);
  RUN_TEST(test_frames_shollow);
#ifdef LED_PIN
  RUN_TEST(test_leds);
#endif
#endif
  return UNITY_END();
}
