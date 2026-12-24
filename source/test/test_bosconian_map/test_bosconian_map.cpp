#include <stdio.h>
#include <string.h>
#include <unity.h>

// Bosconian with its plain ROM and RAM served by the shared memory map
// (mappedZ80): each game must do exactly what it did with its own address
// compare chains. RAM, CPU and sound registers hash to the values recorded
// with the old handlers, in attract and with coin, start, stick and fire
// input. ROM headers come from romconv; without them the tests are skipped.
#if __has_include("../../src/machines/bosconian/bosconian_rom.h")
#define HAVE_ROM 1
#define ENABLE_BOSCONIAN
#define Z80_TABLES_INCLUDED
#include "../../src/emulation/lzma/LzmaDec.c"
#include "../../src/emulation/arena.cpp"
#include "../../src/cpus/z80/Z80.c"
#include "../../src/emulation/blit.cpp"
#include "../../src/emulation/z80_step.cpp"
#include "../../src/cpus/mb88xx/mb88xx.cpp"
#include "../../src/emulation/namco51.cpp"
#include "../../src/emulation/biquad.cpp"
#include "../../src/emulation/namco52.cpp"
#include "../../src/emulation/namco54.cpp"
#include "../../src/emulation/namco_wsg.cpp"
#include "../../src/machines/namco54/namco54_program.cpp"
#define private public
#define protected public
#include "../../src/machines/mappedZ80.cpp"
#include "../../src/machines/bosconian/bosconian.cpp"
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
static const int CPUS = 3;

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
// opcode fetches at the skipped wait loops in test_idle_skip's run, at most
// a quarter of those stepped (the old loops: ~2000 per frame stepped)
static const uint32_t IDLE_FRAMES = 24000;
static const struct { int cpu; unsigned short pc; uint32_t max; } IDLE[] = {
    {0, 0x3143, 200 * IDLE_FRAMES}, {0, 0x0669, 2667398 / 4}, {0, 0x0769, 1781080 / 4},
    {0, 0x067a, 199334 / 4},         {0, 0x067e, 3988186 / 4}, {0, 0x05ba, 50350 / 4},
    {0, 0x06fd, 0xffffffff},        {0, 0x0935, 1762750 / 4}, {0, 0x08d7, 354850 / 4},
    {1, 0x1d2a, 200 * IDLE_FRAMES}, {1, 0x035c, 453316 / 4}, {1, 0x0363, 0xffffffff},
    {1, 0x12c9, 7587904 / 2},  // the last slot of a scan and full ones are stepped
    {2, 0x00a6, 200 * IDLE_FRAMES}};
static const int IDLES = sizeof(IDLE) / sizeof(IDLE[0]);
static uint32_t idleFetches[IDLES];
unsigned char OpZ80_INL(unsigned short a) {
  PROBE(0);
  for (int i = 0; i < IDLES; i++) {
    if (a == IDLE[i].pc && machine->current_cpu % 3 == IDLE[i].cpu) {
      idleFetches[i]++;
    }
  }
  return machine->opZ80(a);
}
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

static void test_bosconian(void) {
  check<bosconian>("bosconian", &bosconian_arena_plan, 6000, false, 0x275605fa);
  check<bosconian>("bosconian", &bosconian_arena_plan, 12000, true, 0x67624eab);
}

// the wait loops run a pass per slice and 06xx edge, not thousands
static void test_idle_skip(void) {
  memset(idleFetches, 0, sizeof(idleFetches));
  run<bosconian>(&bosconian_arena_plan, IDLE_FRAMES, true);
  for (int i = 0; i < IDLES; i++) {
    printf("cpu %d: %u fetches at %04x\n", IDLE[i].cpu, idleFetches[i], IDLE[i].pc);
  }
  for (int i = 0; i < IDLES; i++) {
    TEST_ASSERT_LESS_THAN_UINT32(IDLE[i].max, idleFetches[i]);
  }
}

// RAM and sound registers (not CPU registers: a skip leaves R behind) as
// with every wait loop stepped: the skips change no emulated outcome.
// Hashes recorded with idlePass() returning 0.
static void test_idle_skip_same_ram(void) {
  static const struct { int frames; bool play; uint32_t ram; } RUNS[] = {
    {3000, false, 0x205d4672}, {6000, true, 0xc4caee62}, {24000, true, 0xa7479ca2}};
  for (const auto &r : RUNS) {
    run<bosconian>(&bosconian_arena_plan, r.frames, r.play);
    uint32_t h = hash(2166136261u, memory, sizeof(memory));
    h = hash(h, machine->soundregs, sizeof(machine->soundregs));
    printf("ram %d frames%s: 0x%08x\n", r.frames, r.play ? " play" : "", h);
    TEST_ASSERT_EQUAL_HEX32(r.ram, h);
  }
}
#endif

int main(int, char **) {
  UNITY_BEGIN();
#ifdef HAVE_ROM
  RUN_TEST(test_bosconian);
  RUN_TEST(test_idle_skip);
  RUN_TEST(test_idle_skip_same_ram);
#endif
  return UNITY_END();
}
