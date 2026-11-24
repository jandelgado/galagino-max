#include <new>
#include <stdio.h>
#include <string.h>
#include <unity.h>

// Frogger and Anteater with their ROM (and Anteater's sound RAM) served by
// the shared memory map (mappedZ80): each game must do exactly what it did
// with its own address compare chains. RAM and both CPUs hash to the values
// recorded with the old handlers, in attract and with coin, start and
// stick input. ROM headers come from romconv; without them the tests are
// skipped.
#if __has_include("../../src/machines/frogger/frogger_rom1.h") && \
    __has_include("../../src/machines/anteater/anteater_rom1.h")
#define HAVE_ROM 1
#define ENABLE_FROGGER
#define ENABLE_ANTEATER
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
#include "../../src/machines/frogger/frogger.cpp"
#include "../../src/machines/anteater/anteater.cpp"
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
  oldSoundregs(static_cast<frogger *>(machine)->sound, soundregs, WITH_PORTS);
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
  checkIdleFetches(name, frames);
  TEST_ASSERT_TRUE(machine->game_started);
#endif
}

static void test_frogger(void) {
  check<frogger>("frogger", 6000, false, 0xcfea8f03);
  check<frogger>("frogger", 12000, true, 0xc7a65a33);
}

static void test_anteater(void) {
  check<anteater>("anteater", 6000, false, 0xcb1f70f1);
  check<anteater>("anteater", 12000, true, 0x521d1e98);
}

// MAME frogger_sound_map: 1 KB at 0x4000 mirrored up to 0x5fff; anteater
// konami_sound_map: 1 KB at 0x8000 mirrored up to 0x8fff
static void test_sound_ram_mirror(void) {
  boot<frogger>();
  checkRamMirror(*static_cast<frogger *>(machine), 0x4000, 0x0400, 0x5fff);
  boot<anteater>();
  checkRamMirror(*static_cast<anteater *>(machine), 0x8000, 0x0400, 0x8fff);
}

#include "../frame_trace.h"

// rendered frames, recorded before the cells
static void test_frames(void) {
  boot<frogger>();
  checkFrames("frogger", machine, frame_buffer, keys, 0x6b332896);
  boot<anteater>();
  checkFrames("anteater", machine, frame_buffer, keys, 0x84fcefed);
}

// MAME galaxian_state::sprites_draw (see test_galaxian_map): frogger swaps
// the nibbles of byte 0 first (m_frogger_adjust), anteater does not. One
// sprite at 0x0c40: column (byte 0) - 16, sprites 0-2 one less, line
// byte 3 + 17, flipx = byte 1 bit 6, flipy = bit 7. Measured against MAME
// snapshots (frogger, anteater).
template <class M> static void checkSpritePos(uint8_t column100) {
  boot<M>();
  for (int n = 0; n < 8; n++) {
    for (int flip = 0; flip < 4; flip++) {
      memset(memory + 0xc40, 0, 32);
      memory[0xc40 + 4 * n] = 100;
      memory[0xc40 + 4 * n + 1] = (flip << 6) | 5;
      memory[0xc40 + 4 * n + 3] = 100;
      machine->prepare_frame();
      TEST_ASSERT_EQUAL_INT(1, machine->active_sprites);
      TEST_ASSERT_EQUAL_INT(column100 - (n < 3), machine->sprite[0].x);
      TEST_ASSERT_EQUAL_INT(117, machine->sprite[0].y);
      TEST_ASSERT_EQUAL_INT(flip, machine->sprite[0].flags);
    }
  }
}

static void test_sprite_pos(void) {
  checkSpritePos<frogger>(0x46 - 16);  // 100 = 0x64, nibbles swapped
  checkSpritePos<anteater>(100 - 16);
}

#include "../audio_trace.h"

// rendered audio, recorded before the shared Konami sound board
static void test_audio(void) {
  boot<frogger>();
  checkAudio("frogger", machine, keys, 0x3cc18bc2);
  boot<anteater>();
  checkAudio("anteater", machine, keys, 0xecc87551);
}

// The sound CPU's RC filter select (frogger 0x6000-0x7fff, anteater
// 0x9000-0x9fff) reaches the renderer:
// after the audio run the filters were set at least once.
static void test_filters(void) {
  uint32_t audible;
  boot<frogger>();
  audioHash(machine, keys, 0, 3000, audible);
  TEST_ASSERT_TRUE(static_cast<frogger *>(machine)->sound.filterOn);
  boot<anteater>();
  audioHash(machine, keys, 0, 3000, audible);
  TEST_ASSERT_TRUE(static_cast<anteater *>(machine)->sound.filterOn);
}

// A machine object comes from heap that held the previous game: no member
// may depend on its old bytes. anteater's custom background starts off.
static void test_anteater_starts_clean(void) {
  alignas(anteater) static unsigned char heap[sizeof(anteater)];
  memset(heap, 0xff, sizeof(heap));
  delete machine;
  machine = nullptr;
  Arena::reset();
  anteater *m = new (heap) anteater();
  m->init(&input, frame_buffer, sprites, memory);
  m->reset();
  m->start();
  TEST_ASSERT_EQUAL(0, m->showCustomBackground);
  m->~anteater();
}

// Gameplay sound (explosions) stays below +-AUDIO_MAX: no sample wraps or clips.
static void test_audio_in_range(void) {
  boot<frogger>();
  TEST_ASSERT_EQUAL(0, audioAtLimit(machine, keys));
  boot<anteater>();
  TEST_ASSERT_EQUAL(0, audioAtLimit(machine, keys));
}

#ifdef LED_PIN
#include "../led_trace.h"

// LED colors per frame and menu colors, recorded before the LED helpers
// Pixels of value `color` in each strip from `first` to `last`
static int countColor(short first, short last, unsigned short color) {
  int n = 0;
  for (short row = first; row <= last; row++) {
    memset(frame_buffer, 0, sizeof(frame_buffer));
    machine->render_row(row);
    for (int i = 0; i < 224 * 8; i++) {
      n += frame_buffer[i] == color;
    }
  }
  return n;
}

// MAME frogger_draw_background: river (0, 0, 0x47) for native x < 128,
// panel lines 16-143. anteater_draw_background: sky (0, 0, 0x56) for
// native x < 56, panel lines 16-71, when the background is on.
static void test_background_as_mame(void) {
  static const unsigned short RIVER = 0x0800;  // byte-swapped RGB565
  static const unsigned short SKY = 0x0a00;
  boot<frogger>();
  machine->prepare_frame();
  TEST_ASSERT_TRUE(countColor(2, 17, RIVER) > 224 * 8);
  TEST_ASSERT_EQUAL(0, countColor(2, 17, 0x0808));
  TEST_ASSERT_EQUAL(0, countColor(18, 33, RIVER));

  boot<anteater>();
  static_cast<anteater *>(machine)->showCustomBackground = 1;
  machine->prepare_frame();
  TEST_ASSERT_TRUE(countColor(2, 8, SKY) > 224 * 8);
  TEST_ASSERT_EQUAL(0, countColor(2, 33, 0x0808));
  TEST_ASSERT_EQUAL(0, countColor(9, 33, SKY));
}

static void test_leds(void) {
  boot<frogger>();
  checkLeds("frogger", machine, keys, frogger::MENU_LEDS, 0xb0624e5d, 0xb131c26d);
  boot<anteater>();
  checkLeds("anteater", machine, keys, anteater::MENU_LEDS, 0xd3148866, 0xcbf17c4b);
}
#endif
#endif

int main(int, char **) {
  UNITY_BEGIN();
#ifdef HAVE_ROM
  RUN_TEST(test_frogger);
  RUN_TEST(test_anteater);
  RUN_TEST(test_sound_ram_mirror);
  RUN_TEST(test_frames);
  RUN_TEST(test_sprite_pos);
  RUN_TEST(test_background_as_mame);
  RUN_TEST(test_audio);
  RUN_TEST(test_filters);
  RUN_TEST(test_audio_in_range);
  RUN_TEST(test_anteater_starts_clean);
#ifdef LED_PIN
  RUN_TEST(test_leds);
#endif
#endif
  return UNITY_END();
}
