#include <stdio.h>
#include <string.h>
#include <unity.h>

// The Scramble board family with its ROM and sound RAM served by the shared
// memory map (mappedZ80): each game must do exactly what it did with its
// own address compare chains. RAM and both CPUs hash to the values recorded
// with the old handlers, in attract and with coin, start and stick input.
// ROM headers come from romconv; without them the tests are skipped.
#if __has_include("../../src/machines/scramble/scramble_main_rom.h") && \
    __has_include("../../src/machines/supercobra/supercobra_main_rom.h") && \
    __has_include("../../src/machines/turtles/turtles_main_rom.h") && \
    __has_include("../../src/machines/amidar/amidar_main_rom.h")
#define HAVE_ROM 1
#define ENABLE_SCRAMBLE
#define ENABLE_SUPERCOBRA
#define ENABLE_TURTLES
#define ENABLE_AMIDAR
#include "../../src/emulation/lzma/LzmaDec.c"
#include "../../src/emulation/arena.cpp"
#include "../../src/emulation/blit.cpp"
#include "../../src/cpus/z80/Z80.c"
#include "../../src/emulation/ay8910.cpp"
#include "../../src/machines/tileaddr.cpp"
#define private public
#define protected public
#include "../../src/machines/mappedZ80.cpp"
#define Z80_TABLES_INCLUDED
#include "../../src/emulation/z80_step.cpp"
#include "../../src/machines/konami/konami_sound.cpp"
#include "../konami_sound_state.h"
#include "../../src/machines/galaxianboard/galaxian_board.cpp"
#include "../../src/machines/galaxianboard/galaxian_stars.cpp"
#include "../../src/machines/scramble/scramble.cpp"
#include "../../src/machines/supercobra/supercobra.cpp"
#include "../../src/machines/turtles/turtles.cpp"
#include "../../src/machines/amidar/amidar.cpp"
#undef private
#undef protected
#endif

void setUp(void) {}
void tearDown(void) {}

#ifdef HAVE_ROM
static Input input;
static unsigned short frame_buffer[240 * 8];
static sprite_S sprites[128];
static unsigned char memory[RAMSIZE];
static machineBase *machine;
static unsigned int keys;

unsigned int Input::buttons_get(void) { return keys; }
bool Input::demoSoundsOff(void) { return false; }
#ifdef MAP_PROBE
static uint32_t probe[2][3][64];
#define PROBE(k) probe[machine->current_cpu][k][a >> 10]++
#else
#define PROBE(k)
#endif
extern "C" {
unsigned char OpZ80_INL(unsigned short a) {
  PROBE(0);
  if (machine->current_cpu == 1) {
    countIdleFetch(a);
  }
  return machine->opZ80(a);
}
unsigned char OpPrefixZ80_INL(unsigned short a) { PROBE(0); return machine->opPrefixZ80(a); }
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
template <class M> static void boot(void) {
  static bool arena = false;
  if (!arena) {
    Arena::init();
    arena = true;
  }
  delete machine;
  Arena::reset();  // as the menu does between games
  M *m = new M();
  machine = m;
  idleSound = &m->sound;
  idleFetches = 0;
  machine->init(&input, frame_buffer, sprites, memory);
  machine->reset();
  machine->start();
  machine->start();
}

// RAM of both CPUs, sound registers and CPU registers after `frames` frames
template <class M> static uint32_t run(int frames, bool play) {
  boot<M>();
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
  for (int c = 0; c < 2; c++) {
    h = hash(h, &machine->cpu[c], offsetof(Z80, R) + 1);
  }
  h = hash(h, memory, sizeof(memory));
  uint8_t soundregs[sizeof(machine->soundregs)];
  oldSoundregs(static_cast<scramble *>(machine)->sound, soundregs, WITHOUT_PORTS);
  return hash(h, soundregs, sizeof(soundregs));
}

template <class M> static void check(const char *name, int frames, bool play, uint32_t expect) {
#ifdef MAP_PROBE
  memset(probe, 0, sizeof(probe));
#endif
  const uint32_t h = run<M>(frames, play);
  printf("%s %d frames%s: hash 0x%08x, started %d\n", name, frames, play ? " play" : "", h,
         machine->game_started);
#ifdef MAP_PROBE
  for (int c = 0; c < 2; c++) {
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
  TEST_ASSERT_EQUAL_HEX32(expect, h);
  TEST_ASSERT_TRUE(machine->game_started);
  checkIdleFetches(name, frames);
#endif
}

static void test_scramble(void) {
  check<scramble>("scramble", 6000, false, 0xddc5e5fb);
  check<scramble>("scramble", 12000, true, 0x26ab93f4);
}

static void test_supercobra(void) {
  check<supercobra>("supercobra", 6000, false, 0xe29e9492);
  check<supercobra>("supercobra", 12000, true, 0x9f13db28);
}

static void test_turtles(void) {
  check<turtles>("turtles", 6000, false, 0xa471b1e8);
  check<turtles>("turtles", 12000, true, 0x5b093253);
}

static void test_amidar(void) {
  check<amidar>("amidar", 6000, false, 0xc4101ce5);
  check<amidar>("amidar", 12000, true, 0x49df0dce);
}

// MAME konami_sound_map: 1 KB at 0x8000, mirrored over 0x8000-0x8fff
static void test_sound_ram_mirror(void) {
  boot<scramble>();
  checkRamMirror(*static_cast<scramble *>(machine), 0x8000, 0x0400, 0x8fff);
  boot<supercobra>();
  checkRamMirror(*static_cast<supercobra *>(machine), 0x8000, 0x0400, 0x8fff);
  boot<turtles>();
  checkRamMirror(*static_cast<turtles *>(machine), 0x8000, 0x0400, 0x8fff);
  boot<amidar>();
  checkRamMirror(*static_cast<amidar *>(machine), 0x8000, 0x0400, 0x8fff);
}

#include "../frame_trace.h"

// rendered frames, recorded before the cells
static void test_frames(void) {
  boot<scramble>();
  checkFrames("scramble", machine, frame_buffer, keys, 0xde66759f);
  boot<supercobra>();
  checkFrames("supercobra", machine, frame_buffer, keys, 0x42530c04);
  boot<turtles>();
  checkFrames("turtles", machine, frame_buffer, keys, 0xeee8ca51);
  boot<amidar>();
  checkFrames("amidar", machine, frame_buffer, keys, 0xdf9310b0);
}

#include "../audio_trace.h"

// rendered audio, recorded before the shared Konami sound board. The
// attract mode is silent and a coin during the ROM test is lost: the key
// script starts after BOOT_FRAMES.
static void test_audio(void) {
  static const int BOOT_FRAMES = 1000;
  boot<scramble>();
  checkAudio("scramble", machine, keys, 0x90b98bd3, BOOT_FRAMES);
  boot<supercobra>();
  checkAudio("supercobra", machine, keys, 0x48c6a477, BOOT_FRAMES);
  boot<turtles>();
  checkAudio("turtles", machine, keys, 0x16a6834f, BOOT_FRAMES);
  boot<amidar>();
  checkAudio("amidar", machine, keys, 0xfcd8785f, BOOT_FRAMES);
}

// The sound CPU's RC filter select (0x9000) reaches the renderer: after the audio
// run the filters were set at least once.
static void test_filters(void) {
  static const int BOOT_FRAMES = 1000;
  uint32_t audible;
  boot<turtles>();
  audioHash(machine, keys, BOOT_FRAMES, 3000, audible);
  TEST_ASSERT_TRUE(static_cast<turtles *>(machine)->sound.filterOn);
}

// Gameplay sound (explosions) stays below +-AUDIO_MAX: no sample wraps or clips.
static void test_audio_in_range(void) {
  static const int BOOT_FRAMES = 1000;
  boot<scramble>();
  TEST_ASSERT_EQUAL(0, audioAtLimit(machine, keys, BOOT_FRAMES));
  boot<supercobra>();
  TEST_ASSERT_EQUAL(0, audioAtLimit(machine, keys, BOOT_FRAMES));
  boot<turtles>();
  TEST_ASSERT_EQUAL(0, audioAtLimit(machine, keys, BOOT_FRAMES));
  boot<amidar>();
  TEST_ASSERT_EQUAL(0, audioAtLimit(machine, keys, BOOT_FRAMES));
}

#ifdef LED_PIN
#include "../led_trace.h"

// LED colors per frame and menu colors, recorded before the LED helpers
static void test_leds(void) {
  boot<scramble>();
  checkLeds("scramble", machine, keys, scramble::MENU_LEDS, 0x94e21904, 0xe740dbc2);
  boot<supercobra>();
  checkLeds("supercobra", machine, keys, supercobra::MENU_LEDS, 0xf702a8dd, 0x891ee4c2);
  boot<turtles>();
  checkLeds("turtles", machine, keys, turtles::MENU_LEDS, 0x549fe0d9, 0x62b18202);
  boot<amidar>();
  checkLeds("amidar", machine, keys, amidar::MENU_LEDS, 0x7d34bf38, 0x891ee4c2);
}
#endif
#endif

int main(int, char **) {
  UNITY_BEGIN();
#ifdef HAVE_ROM
  RUN_TEST(test_scramble);
  RUN_TEST(test_supercobra);
  RUN_TEST(test_turtles);
  RUN_TEST(test_amidar);
  RUN_TEST(test_sound_ram_mirror);
  RUN_TEST(test_frames);
  RUN_TEST(test_audio);
  RUN_TEST(test_filters);
  RUN_TEST(test_audio_in_range);
#ifdef LED_PIN
  RUN_TEST(test_leds);
#endif
#endif
  return UNITY_END();
}
