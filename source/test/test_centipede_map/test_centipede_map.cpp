#include <stddef.h>
#include <stdio.h>
#include <string.h>
#include <unity.h>

// Centipede with its plain RAM and ROM served by the 6502 memory map: the
// game must do exactly what it did with its own address compare chain. RAM,
// CPU and sound registers hash to the values recorded with the old handlers,
// in attract and with coin, start, stick and fire input. ROM headers come
// from romconv; without them the tests are skipped.
#if __has_include("../../src/machines/centipede/centipede_rom.h")
#define HAVE_ROM 1
#define ENABLE_CENTIPEDE
#include "../../src/emulation/lzma/LzmaDec.c"
#include "../../src/emulation/arena.cpp"
#include "../../src/emulation/blit.cpp"
#include "../../src/cpus/z80/Z80.c"  // machineBase::reset
#include "../../src/cpus/m6502/m6502.c"
#define private public
#define protected public
#include "../../src/machines/centipede/centipede_board.cpp"
#include "../../src/machines/centipede/centipede.cpp"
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
static centipede *machine;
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
  machine = new centipede();
  machine->init(&input, frame_buffer, sprites, memory);
  machine->reset();
  machine->start();
  machine->start();
}

static const uint16_t RAM_BYTES = 0x800;

// RAM, CPU registers and sound registers after `frames` frames
static uint32_t run(int frames, bool play) {
  boot();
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

  // registers up to the hooks: pc, a, x, y, sp, p
  uint32_t h = hash(2166136261u, &machine->m_cpu, offsetof(m6502_t, read));
  h = hash(h, &machine->m_cpu.irq, 2);
  h = hash(h, memory, RAM_BYTES);
  h = hash(h, machine->palette_ram, sizeof(machine->palette_ram));
  return hash(h, machine->soundregs, sizeof(machine->soundregs));
}

static void check(int frames, bool play, uint32_t expect) {
  const uint32_t h = run(frames, play);
  printf("centipede %d frames%s: hash 0x%08x\n", frames, play ? " play" : "", h);
  TEST_ASSERT_EQUAL_HEX32(expect, h);
}

static void test_centipede(void) {
  check(6000, false, 0x58e2ff6d);
  check(12000, false, 0xf83fe6a9);
  check(12000, true, 0xf1a23fdc);
}

#include "../frame_trace.h"

// rendered frames, recorded before the cells / blit change
static void test_frames(void) {
  boot();
  checkFrames("centipede", machine, frame_buffer, keys, 0x0abf388d);
}

// paths the frames above miss: flipped and high bank tiles, sprites with a
// transparent pen color
static void forceTiles(machineBase *m, int n) {
  ((centipede *)m)->vblank.publish([n](centipede::VideoState &v) {
    for (int i = n % 3; i < centipede::SPRITE_OFS; i += 3) {
      v.ram[i] ^= (i & 1) ? 0x40 : 0xc0;
    }
    for (int i = 0; i < 16; i++) {
      v.ram[centipede::SPRITE_OFS + 0x30 + i] &= (uint8_t)~(3 << (2 * (n % 3)));
    }
  });
}

static void test_frames_forced(void) {
  boot();
  checkFrames("centipede forced", machine, frame_buffer, keys, 0x0fb3478d, forceTiles);
}
#endif

int main(int, char **) {
  UNITY_BEGIN();
#ifdef HAVE_ROM
  RUN_TEST(test_centipede);
  RUN_TEST(test_frames);
  RUN_TEST(test_frames_forced);
#endif
  return UNITY_END();
}
