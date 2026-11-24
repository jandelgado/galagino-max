#include <stdio.h>
#include <string.h>
#include <unity.h>

// Galaxian with its plain ROM and RAM served by the shared memory map
// (mappedZ80): each game must do exactly what it did with its own address
// compare chains. RAM, CPU and sound registers hash to the values recorded
// with the old handlers, in attract and with coin, start, stick and fire
// input. ROM headers come from romconv; without them the tests are skipped.
#if __has_include("../../src/machines/galaxian/galaxian_rom.h")
#define HAVE_ROM 1
#define ENABLE_GALAXIAN
#include "../../src/emulation/lzma/LzmaDec.c"
#include "../../src/emulation/arena.cpp"
#include "../../src/emulation/blit.cpp"
#include "../../src/cpus/z80/Z80.c"
#include "../../src/machines/galaxian/galaxian_sound.cpp"
#include "../../src/machines/tileaddr.cpp"
#define private public
#define protected public
#include "../../src/machines/mappedZ80.cpp"
#include "../../src/machines/galaxianboard/galaxian_board.cpp"
#include "../../src/machines/galaxianboard/galaxian_stars.cpp"
#include "../../src/machines/galaxian/galaxian.cpp"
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

static void test_galaxian(void) {
  check<galaxian>("galaxian", nullptr, 6000, false, 0x6a93d93e);
  check<galaxian>("galaxian", nullptr, 12000, true, 0xca4f3316);
}

#include "../frame_trace.h"

// rendered frames, recorded before the cells
static void test_frames(void) {
  boot<galaxian>(nullptr);
  checkFrames("galaxian", machine, frame_buffer, keys, 0xb826149e);
}

// MAME galaxian_state::sprites_draw: sy = 240 - (byte 0 - (sprite < 3)),
// sx = byte 3 + 1, flipx = byte 1 bit 6, flipy = bit 7; ROT90 over the
// visible lines 16-239: column = byte 0 - 16, sprites 0-2 one less, line =
// byte 3 + 17. Measured against MAME snapshots (galaxian, scramble, frogger).
static void test_sprite_pos(void) {
  boot<galaxian>(nullptr);
  galaxianBoard *board = static_cast<galaxian *>(machine);
  for (int n = 0; n < 8; n++) {
    for (int flip = 0; flip < 4; flip++) {
      uint8_t ram[32] = {0};
      ram[4 * n] = 100;
      ram[4 * n + 1] = (flip << 6) | 5;
      ram[4 * n + 2] = 3;
      ram[4 * n + 3] = 100;
      board->scanSprites(ram);
      TEST_ASSERT_EQUAL_INT(1, machine->active_sprites);
      TEST_ASSERT_EQUAL_INT(84 - (n < 3), machine->sprite[0].x);
      TEST_ASSERT_EQUAL_INT(117, machine->sprite[0].y);
      TEST_ASSERT_EQUAL_INT(flip, machine->sprite[0].flags);
    }
  }
}

// MAME sprites_draw: the line buffer drops the first 16 + 1 pixels (native
// x < 17), panel lines < 33. We drew sprites from line 16 on (mooncrst:
// an alien over the score). Every code at line 24: strip 3 empty, strip 4
// line 32 empty, lines 33-39 drawn for some code.
static void test_sprite_clip(void) {
  boot<galaxian>(nullptr);
  galaxianBoard *board = static_cast<galaxian *>(machine);
  bool drawn = false;
  for (int code = 0; code < 64; code++) {
    machine->active_sprites = 1;
    machine->sprite[0] = sprite_S();
    machine->sprite[0].code = code;
    machine->sprite[0].color = 3;
    machine->sprite[0].x = 100;
    machine->sprite[0].y = 24;
    for (int row = 3; row <= 4; row++) {
      memset(frame_buffer, 0, sizeof(frame_buffer));
      board->drawSprites(row);
      for (int i = 0; i < 224 * 8; i++) {
        const bool hidden = row == 3 || i < 224;
        if (hidden) {
          TEST_ASSERT_EQUAL_HEX16(0, frame_buffer[i]);
        } else {
          drawn |= frame_buffer[i] != 0;
        }
      }
    }
  }
  TEST_ASSERT_TRUE(drawn);
}

#ifdef LED_PIN
#include "../led_trace.h"

// LED colors per frame and menu colors, recorded before the LED helpers
static void test_leds(void) {
  boot<galaxian>(nullptr);
  checkLeds("galaxian", machine, keys, galaxian::MENU_LEDS, 0x2a810eb9, 0xa0fc1819);
}
#endif
#endif

int main(int, char **) {
  UNITY_BEGIN();
#ifdef HAVE_ROM
  RUN_TEST(test_galaxian);
  RUN_TEST(test_frames);
  RUN_TEST(test_sprite_pos);
  RUN_TEST(test_sprite_clip);
#ifdef LED_PIN
  RUN_TEST(test_leds);
#endif
#endif
  return UNITY_END();
}
