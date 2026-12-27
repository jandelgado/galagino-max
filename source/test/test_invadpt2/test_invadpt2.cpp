#include <stdio.h>
#include <string.h>
#include <unity.h>

// Space Invaders Part II on the Space Invaders board: RAM, sound registers and
// frames hash to values recorded from code whose render matched MAME snapshots
// pixel for pixel; inputs, color board and amplifier latch as in MAME. ROM
// headers come from romconv (./convert.sh invadpt2): without them the tests
// are skipped.
#if __has_include("../../src/machines/invadpt2/invadpt2_rom.h")
#define HAVE_ROM 1
#define ENABLE_INVADPT2
#include "../../src/emulation/lzma/LzmaDec.c"
#include "../../src/emulation/arena.cpp"
#include "../../src/cpus/z80/Z80.c"
#include "../../src/machines/spaceinvaders/spaceinvaders_sound.cpp"
#define private public
#define protected public
#include "../../src/machines/mappedZ80.cpp"
#include "../../src/machines/spaceinvaders/spaceinvaders.cpp"
#include "../../src/machines/invadpt2/invadpt2.cpp"
#undef private
#undef protected
#include "../frame_trace.h"
#endif

void setUp(void) {}
void tearDown(void) {}

#ifdef HAVE_ROM
static const int WIDTH = 224;
static Input input;
static uint16_t frame_buffer[WIDTH * 8];
static sprite_S sprites[128];
static unsigned char memory[RAMSIZE];
static invadpt2 *machine;
static unsigned int keys;

unsigned int Input::buttons_get(void) { return keys; }
bool Input::demoSoundsOff(void) { return false; }
extern "C" {
unsigned char OpZ80_INL(unsigned short a) { return machine->opZ80(a); }
unsigned char OpPrefixZ80_INL(unsigned short a) { return machine->opPrefixZ80(a); }
unsigned char RdZ80(unsigned short a) { return machine->rdZ80(a); }
void WrZ80(unsigned short a, unsigned char v) { machine->wrZ80(a, v); }
unsigned char InZ80(unsigned short p) { return machine->inZ80(p); }
void OutZ80(unsigned short p, unsigned char v) { machine->outZ80(p, v); }
void PatchZ80(Z80 *) {}
word LoopZ80(Z80 *) { return INT_NONE; }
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
  Arena::reset();
  machine = new invadpt2();
  machine->init(&input, frame_buffer, sprites, memory);
  machine->reset();
  machine->start();
  machine->start();
  keys = 0;
}

static uint32_t stateHash(int frames, bool play) {
  boot();
  uint32_t seed = TRACE_SEED;
  for (int f = 0; f < frames; f++) {
    keys = play ? traceKeys(f, seed) : 0;
    machine->run_frame();
  }
  uint32_t h = frameBytesHash(2166136261u, memory, sizeof(memory));
  h = frameBytesHash(h, machine->soundregs, sizeof(machine->soundregs));
  printf("invadpt2 %d frames%s: 0x%08x\n", frames, play ? " play" : "", h);
  return h;
}

static void test_attract_and_play(void) {
  const uint32_t attract = stateHash(6000, false);
  TEST_ASSERT_TRUE(machine->game_started);
  const uint32_t play = stateHash(6000, true);
  TEST_ASSERT_EQUAL_HEX32(0xe34cd1c5, attract);
  TEST_ASSERT_EQUAL_HEX32(0x76725159, play);
}

static void test_frames(void) {
  boot();
  checkFrames("invadpt2", machine, frame_buffer, keys, 0x9378d2c5);
}

static void test_high_rom(void) {
  boot();
  const uint8_t *rom = machine->spaceinvaders_rom.data();
  TEST_ASSERT_EQUAL_HEX8(rom[0x2000], machine->rdZ80(0x4000));
  TEST_ASSERT_EQUAL_HEX8(rom[0x27ff], machine->rdZ80(0x47ff));
  TEST_ASSERT_EQUAL_HEX8(rom[0x2000], machine->rdZ80(0xc000));
  machine->wrZ80(0x6001, 0x5a);  // RAM mirror
  TEST_ASSERT_EQUAL_HEX8(0x5a, machine->rdZ80(0x2001));
}

static uint8_t port(int p, unsigned int k) {
  keys = k;
  const uint8_t v = machine->inZ80(p);
  keys = 0;
  return v;
}

static void test_inputs(void) {
  boot();
  TEST_ASSERT_EQUAL_HEX8(0xf4, port(0, 0));
  TEST_ASSERT_EQUAL_HEX8(0x81, port(1, 0));
  TEST_ASSERT_EQUAL_HEX8(0x80, port(1, BUTTON_COIN));
  TEST_ASSERT_EQUAL_HEX8(0x85, port(1, BUTTON_START));
  TEST_ASSERT_EQUAL_HEX8(0x81, port(1, BUTTON_EXTRA));  // no second player start
  TEST_ASSERT_EQUAL_HEX8(0x91, port(1, BUTTON_FIRE));
  TEST_ASSERT_EQUAL_HEX8(0xa1, port(1, BUTTON_LEFT));
  TEST_ASSERT_EQUAL_HEX8(0xc1, port(1, BUTTON_RIGHT));
  TEST_ASSERT_EQUAL_HEX8(0x00, port(2, 0));  // bit 2 would be tilt
  TEST_ASSERT_EQUAL_HEX8(0x70, port(2, BUTTON_FIRE | BUTTON_LEFT | BUTTON_RIGHT));
}

// port 3 bit 5 is the amplifier: without it every sound bit is mute
static void test_amplifier(void) {
  boot();
  machine->outZ80(3, 0x02);
  machine->outZ80(5, 0x01);
  TEST_ASSERT_EQUAL_HEX8(0, machine->soundregs[0]);
  TEST_ASSERT_EQUAL_HEX8(0, machine->soundregs[1]);
  machine->outZ80(3, 0x22);
  TEST_ASSERT_EQUAL_HEX8(0x22, machine->soundregs[0]);
  TEST_ASSERT_EQUAL_HEX8(0x01, machine->soundregs[1]);
}

static uint16_t litColor(int strip, int column) {
  memset(frame_buffer, 0, sizeof(frame_buffer));
  machine->render_row(strip);
  return frame_buffer[column];
}

static void test_color_board(void) {
  boot();
  memset(memory + VRAM_OFFSET, 0xff, 0x1c00);
  const uint8_t *map = machine->invadpt2_colors.data();
  int differ = 0;
  for (int strip = 2; strip < 34; strip++) {
    for (int tile = 0; tile < 28; tile++) {
      const int cell = (tile + 4) * 32 + 33 - strip;
      machine->outZ80(5, 0);
      TEST_ASSERT_EQUAL_HEX16(PALETTE[map[cell]], litColor(strip, tile * 8));
      machine->outZ80(5, 0x20);
      TEST_ASSERT_EQUAL_HEX16(PALETTE[map[0x400 + cell]], litColor(strip, tile * 8));
      differ += map[cell] != map[0x400 + cell];
    }
  }
  TEST_ASSERT_GREATER_THAN(0, differ);  // the second player has its own colors
  machine->outZ80(3, 0x04);
  TEST_ASSERT_EQUAL_HEX16(COL_RED, litColor(2, 0));
  machine->outZ80(3, 0x00);
  TEST_ASSERT_EQUAL_HEX16(0, litColor(1, 0));
  TEST_ASSERT_EQUAL_HEX16(0, litColor(34, 0));
}

#ifdef LED_PIN
static void test_leds(void) {
  boot();
  CRGB leds[NUM_LEDS];
  machine->gameLeds(leds);
  TEST_ASSERT_EQUAL_MEMORY(invadpt2::MENU_LEDS, leds, sizeof(leds));
  machine->outZ80(3, 0x04);
  machine->gameLeds(leds);
  TEST_ASSERT_EQUAL_HEX8(0xff, leds[0].r);
  TEST_ASSERT_EQUAL_HEX8(0, leds[0].g);
}
#endif
#endif

int main(int, char **) {
  UNITY_BEGIN();
#ifdef HAVE_ROM
  RUN_TEST(test_attract_and_play);
  RUN_TEST(test_frames);
  RUN_TEST(test_high_rom);
  RUN_TEST(test_inputs);
  RUN_TEST(test_amplifier);
  RUN_TEST(test_color_board);
#ifdef LED_PIN
  RUN_TEST(test_leds);
#endif
#endif
  return UNITY_END();
}
