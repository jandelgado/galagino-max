#include <stdio.h>
#include <string.h>
#include <unity.h>

// Tutankham (sound Z80) with its plain ROM and RAM served by the shared memory map
// (mappedZ80): each game must do exactly what it did with its own address
// compare chains. RAM, CPU and sound registers hash to the values recorded
// with the old handlers (again when the main CPU got MAME's cycles per
// frame), in attract and with coin, start, stick and fire input. ROM
// headers come from romconv; without them the tests are skipped.
#if __has_include("../../src/machines/tutankhm/tutankhm_rom.h")
#define HAVE_ROM 1
#define ENABLE_TUTANKHM
#include "../../src/emulation/lzma/LzmaDec.c"
#include "../../src/emulation/arena.cpp"
#include "../../src/cpus/z80/Z80.c"
#include "../../src/cpus/m6809/m6809.c"
#include "../../src/emulation/ay8910.cpp"
#define private public
#define protected public
#include "../../src/machines/mappedZ80.cpp"
#define Z80_TABLES_INCLUDED
#include "../../src/emulation/z80_step.cpp"
#include "../../src/machines/konami/konami_sound.cpp"
#include "../../src/machines/tutankhm/tutankhm.cpp"
#include "../konami_sound_state.h"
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
static tutankhm *machine;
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
unsigned char m6809_read(m6809_state *s, uint16_t a) { return machine->m6809_read(s, a); }
unsigned char m6809_read_opcode(m6809_state *s, uint16_t a) { return machine->m6809_read_opcode(s, a); }
void m6809_write(m6809_state *s, uint16_t a, uint8_t v) { machine->m6809_write(s, a, v); }
extern "C" {
unsigned char OpZ80_INL(unsigned short a) {
  PROBE(0);
  countIdleFetch(a);  // the sound Z80 is the only one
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
  idleSound = &m->sound;
  idleFetches = 0;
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
  // registers only: m6809_state also holds an Arena pointer
  const m6809_state &c = m->main_cpu;
  const uint32_t regs[] = {c.A, c.B, c.X, c.Y, c.U, c.S, c.PC, c.DP, c.CC, (uint32_t)c.total_cycles,
                           c.irq_pending, c.firq_pending, c.nmi_pending, c.halted};
  h = hash(h, regs, sizeof(regs));
  h = hash(h, m->videoram, 32768);
  h = hash(h, m->snd_ram, sizeof(m->snd_ram));
  const KonamiSound &s = m->sound;
  h = hash(h, s.regs, sizeof(s.regs));
  const uint32_t state[] = {m->irq_enable, m->irq_toggle, m->scroll_reg, s.latchValue, s.irqPending,
                            s.addr[0], s.addr[1], s.timerCycles, s.irqLast, (uint32_t)s.debt};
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
  checkIdleFetches(name, frames);
  TEST_ASSERT_TRUE(machine->game_started);
#endif
}

static void test_tutankhm(void) {
  check<tutankhm>("tutankhm", nullptr, 6000, false, 0x1e2e0d9a);
  check<tutankhm>("tutankhm", nullptr, 12000, true, 0x0e68b8de);
}

// The demo scrolls from the same frames on as in MAME: the main CPU gets as
// many cycles per frame (fewer: slow frames while a maze loads).
static void test_demo_timing(void) {
  static const uint16_t MAME_SCROLL_START[] = {1272, 1320, 1400, 1522, 1684, 1732, 1780, 1876,
                                               4526, 4574, 4654, 4776}; // two demos
  static const uint8_t STILL = 8; // frames without a step before a start
  tutankhm *m = boot<tutankhm>(nullptr);
  uint8_t last = 0, still = 0, found = 0;
  for (uint16_t f = 1; f <= MAME_SCROLL_START[11]; f++) {
    m->run_frame();
    m->prepare_frame();
    const bool moved = m->video.scroll != last;
    if (moved && still >= STILL && (f <= MAME_SCROLL_START[7] || f >= 4500)) {
      TEST_ASSERT_EQUAL_UINT16(MAME_SCROLL_START[found], f);
      found++;
    }
    still = moved ? 0 : still < STILL ? still + 1 : STILL;
    last = m->video.scroll;
  }
  TEST_ASSERT_EQUAL_UINT8(12, found);
}

// The video core draws a frame while the CPU works on the next one: the
// picture is the bitmap, scroll and palette of the frame that ended.
static void test_picture_of_one_frame(void) {
  static const int FIRST = 1260, LAST = 1400;  // a demo that scrolls
  static const int STRIPS = 32, TOP_STRIP = 2, WIDTH = 224;
  static uint8_t bitmap[32768];
  uint16_t palette[16];
  tutankhm *m = boot<tutankhm>(nullptr);
  for (int f = 0; f < FIRST; f++) {
    m->run_frame();
  }
  for (int f = FIRST; f < LAST; f++) {
    m->prepare_frame();
    memcpy(bitmap, m->videoram, sizeof(bitmap));
    memcpy(palette, m->palette_rgb565, sizeof(palette));
    const uint8_t scroll = m->scroll_reg;

    m->run_frame();
    for (int s = 0; s < STRIPS; s++) {
      m->render_row(TOP_STRIP + s);
      for (int i = 0; i < 8 * WIDTH; i++) {
        const int x = 255 - (s * 8 + i / WIDTH);
        const uint8_t y = 16 + i % WIDTH + (x < 192 ? scroll : 0);
        const uint8_t two = bitmap[y * 128 + x / 2];
        TEST_ASSERT_EQUAL_HEX16(palette[x & 1 ? two >> 4 : two & 0x0f], frame_buffer[i]);
      }
    }
  }
}

#include "../audio_trace.h"

// rendered audio, recorded before the shared Konami sound board
static void test_audio(void) {
  boot<tutankhm>(nullptr);
  checkAudio("tutankhm", machine, keys, 0xb503e00d);
}

// The sound CPU's RC filter select (0x8000-0xffff) reaches the renderer: after the audio
// run the filters were set at least once.
static void test_filters(void) {
  uint32_t audible;
  boot<tutankhm>(nullptr);
  audioHash(machine, keys, 0, 3000, audible);
  TEST_ASSERT_TRUE(static_cast<tutankhm *>(machine)->sound.filterOn);
}

// Gameplay sound (explosions) stays below +-AUDIO_MAX: no sample wraps or clips.
static void test_audio_in_range(void) {
  boot<tutankhm>(nullptr);
  TEST_ASSERT_EQUAL(0, audioAtLimit(machine, keys));
}

#ifdef LED_PIN
#include "../led_trace.h"

// LED colors per frame and menu colors, recorded before the LED helpers
static void test_leds(void) {
  boot<tutankhm>(nullptr);
  checkLeds("tutankhm", machine, keys, tutankhm::MENU_LEDS, 0xb1438a0d, 0x2f905182);
}
#endif
#endif

int main(int, char **) {
  UNITY_BEGIN();
#ifdef HAVE_ROM
  RUN_TEST(test_tutankhm);
  RUN_TEST(test_demo_timing);
  RUN_TEST(test_picture_of_one_frame);
  RUN_TEST(test_audio);
  RUN_TEST(test_filters);
  RUN_TEST(test_audio_in_range);
#ifdef LED_PIN
  RUN_TEST(test_leds);
#endif
#endif
  return UNITY_END();
}
