#include <stddef.h>
#include <stdio.h>
#include <string.h>
#include <unity.h>

// Eggs with its plain RAM and ROM served by the 6502 memory map: the
// game must do exactly what it did with its own address compare chain. RAM,
// CPU, video and sound registers hash to the values recorded with the
// old handlers, in attract and with coin, start, stick and fire input. ROM
// headers come from romconv; without them the tests are skipped.
#if __has_include("../../src/machines/scregg/scregg_rom.h")
#define HAVE_ROM 1
#define ENABLE_SCREGG
#include "../../src/emulation/lzma/LzmaDec.c"
#include "../../src/emulation/arena.cpp"
#include "../../src/emulation/blit.cpp"
#include "../../src/cpus/z80/Z80.c"  // machineBase::reset
#include "../../src/cpus/m6502/m6502.c"
#define private public
#define protected public
#include "../../src/machines/scregg/scregg.cpp"
#include "../ay_state.h"
#include "../audio_range.h"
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
static scregg *machine;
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
  Arena::reserve(&scregg_arena_plan);
  machine = new scregg();
  machine->init(&input, frame_buffer, sprites, memory);
  machine->reset();
  machine->start();
  machine->start();
}

static const uint16_t RAM_BYTES = scregg::MEM_FREE;  // work, video and color RAM

// RAM, CPU registers, video and sound state after `frames` frames
static uint32_t run(int frames, bool play) {
  boot();
  uint32_t seed = 3;
  for (int f = 0; f < frames; f++) {
    hal::host::setMicros(f * 16667ull);  // coin pulse timer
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

  scregg *m = machine;
  // registers up to the hooks: pc, a, x, y, sp, p
  uint32_t h = hash(2166136261u, &m->m_cpu, offsetof(m6502_t, read));
  h = hash(h, &m->m_cpu.irq, 2);
  h = hash(h, memory, RAM_BYTES);
  uint8_t soundregs[SOUNDREGS_SIZE];
  aySoundregs(m->ay, soundregs, WITH_PORTS);
  h = hash(h, soundregs, sizeof(soundregs));
  const uint8_t regs[] = {m->ay_address[0], m->ay_address[1], m->flip_screen, m->vblank,
                          m->coin_latched};
  h = hash(h, regs, sizeof(regs));
  const uint32_t coin_pulse_until = m->coin_pulse_until;
  return hash(h, &coin_pulse_until, sizeof(coin_pulse_until));
}

static uint32_t hashed(int frames, bool play) {
  const uint32_t h = run(frames, play);
  printf("scregg %d frames%s: hash 0x%08x\n", frames, play ? " play" : "", h);
  return h;
}

static void test_scregg(void) {
  const uint32_t attract = hashed(6000, false), attract2 = hashed(12000, false);
  const uint32_t play = hashed(12000, true);
  TEST_ASSERT_TRUE(play != attract2);
  TEST_ASSERT_EQUAL_HEX32(0x68e6c95d, attract);
  TEST_ASSERT_EQUAL_HEX32(0x65463b09, attract2);
  TEST_ASSERT_EQUAL_HEX32(0xb2b9756f, play);
}

#include "../frame_trace.h"

// rendered frames, recorded before the cells
static void test_frames(void) {
  boot();
  checkFrames("scregg", machine, frame_buffer, keys, 0x06f8ec6e);
}

static void test_audio_range(void) {
  boot();
  checkAudioRange(machine, machine->ay);
}
#endif

int main(int, char **) {
  UNITY_BEGIN();
#ifdef HAVE_ROM
  RUN_TEST(test_scregg);
  RUN_TEST(test_audio_range);
  RUN_TEST(test_frames);
#endif
  return UNITY_END();
}
