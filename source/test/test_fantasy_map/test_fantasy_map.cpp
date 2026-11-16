#include <stddef.h>
#include <stdio.h>
#include <string.h>
#include <unity.h>

// Fantasy with its plain RAM and ROM served by the 6502 memory map: the
// game must do exactly what it did with its own address compare chain. RAM,
// CPU, char dirty flags and sound registers hash to the values recorded with the
// old handlers, in attract and with coin, start, stick and fire input. ROM
// headers come from romconv; without them the tests are skipped.
#if __has_include("../../src/machines/fantasy/fantasy_rom.h")
#define HAVE_ROM 1
#define ENABLE_FANTASY
#include "../../src/emulation/lzma/LzmaDec.c"
#include "../../src/emulation/arena.cpp"
#include "../../src/emulation/blit.cpp"
#include "../../src/machines/vanguard/snk6502_video.cpp"
#include "../../src/cpus/z80/Z80.c"  // machineBase::reset
#include "../../src/cpus/m6502/m6502.c"
#define private public
#define protected public
#include "../../src/machines/fantasy/fantasy_board.cpp"
#include "../../src/machines/fantasy/fantasy.cpp"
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
static fantasy *machine;
static unsigned int keys;

unsigned int Input::buttons_get(void) { return keys; }
bool Input::demoSoundsOff(void) { return false; }

// Z80 callbacks of machineBase, not used by a 6502 machine
extern "C" {
unsigned char OpZ80_INL(unsigned short) { return 0; }
unsigned char OpPrefixZ80_INL(unsigned short) { return 0; }
unsigned char RdZ80(unsigned short) { return 0; }
void WrZ80(unsigned short, unsigned char) {}
unsigned char InZ80(unsigned short) { return 0; }
void OutZ80(unsigned short, unsigned char) {}
void PatchZ80(Z80 *) {}
word LoopZ80(Z80 *) { return INT_QUIT; }
}

static uint32_t hash(uint32_t h, const void *data, size_t n) {
  const uint8_t *p = (const uint8_t *)data;
  for (size_t i = 0; i < n; i++) {
    h = (h ^ p[i]) * 16777619u;
  }
  return h;
}

// the machine's lifecycle as emulation_start() runs it
static void boot(void) {
  static bool arena = false;
  if (!arena) {
    Arena::init();
    arena = true;
  }
  delete machine;
  machine = nullptr;
  Arena::reset();  // as the menu does between games
  machine = new fantasy();
  machine->init(&input, frame_buffer, sprites, memory);
  machine->reset();
  machine->start();
  machine->start();
}

static const uint16_t RAM_BYTES = 0x2000;  // work, tile and char RAM

// RAM, CPU registers, char dirty flags, video and sound state after `frames` frames
static uint32_t run(int frames, bool play) {
  boot();
  uint32_t seed = 3;
  uint32_t dirty = 2166136261u;  // chars written, per frame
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
    dirty = hash(dirty, (const void *)machine->fg_dirty, sizeof(machine->fg_dirty));
    memset((void *)machine->fg_dirty, 0, sizeof(machine->fg_dirty));
  }
  keys = 0;

  fantasy *m = machine;
  // registers up to the hooks: pc, a, x, y, sp, p
  uint32_t h = hash(2166136261u, &m->m_cpu, offsetof(m6502_t, read));
  h = hash(h, &m->m_cpu.irq, 2);
  h = hash(h, memory, RAM_BYTES);
  h = hash(h, &dirty, sizeof(dirty));
  h = hash(h, m->soundregs, sizeof(m->soundregs));
  const uint8_t regs[] = {m->scroll_x, m->scroll_y, m->backcolor, m->charbank, m->flip_screen,
                          m->music_muted[0], m->music_muted[1], m->music_muted[2], m->coin_down,
                          m->speech_cmd, m->speech_data_bytes};
  h = hash(h, regs, sizeof(regs));
  const uint32_t speech_addr = m->speech_addr;
  return hash(h, &speech_addr, sizeof(speech_addr));
}

static uint32_t hashed(int frames, bool play) {
  const uint32_t h = run(frames, play);
  printf("fantasy %d frames%s: hash 0x%08x\n", frames, play ? " play" : "", h);
  return h;
}

static void test_fantasy(void) {
  const uint32_t attract = hashed(6000, false), attract2 = hashed(12000, false);
  const uint32_t play = hashed(12000, true);
  TEST_ASSERT_TRUE(play != attract2);
  TEST_ASSERT_EQUAL_HEX32(0x474c51fc, attract);
  TEST_ASSERT_EQUAL_HEX32(0x703afd35, attract2);
  TEST_ASSERT_EQUAL_HEX32(0x6e8babef, play);
}

#include "../frame_trace.h"

// rendered frames, recorded before the cells / blit change
static void test_frames(void) {
  boot();
  checkFrames("fantasy", machine, frame_buffer, keys, 0xbdbeb03e);
}

// paths the frames above miss: flipped screen, back colors, both char
// banks, scroll phases (no seqlock: the latches render reads)
static void forceFlip(machineBase *m, int n) {
  fantasy *g = (fantasy *)m;
  g->flip_screen = (n & 1) ? 0x80 : 0;
  g->backcolor = (uint8_t)(n % 8);
  g->charbank = (n >> 1) & 1;
  g->scroll_x = (uint8_t)(n * 3);
  g->scroll_y = (uint8_t)(n * 5);
}

static void test_frames_forced(void) {
  boot();
  checkFrames("fantasy forced", machine, frame_buffer, keys, 0x29bf374a, forceFlip);
}
#endif

int main(int, char **) {
  UNITY_BEGIN();
#ifdef HAVE_ROM
  RUN_TEST(test_fantasy);
  RUN_TEST(test_frames);
  RUN_TEST(test_frames_forced);
#endif
  return UNITY_END();
}
