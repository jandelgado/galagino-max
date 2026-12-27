#include <stdio.h>
#include <string.h>
#include <unity.h>

// Crazy Kong: memory map, inputs, video and sample player as in MAME's
// driver. RAM, sound registers and frames hash to values recorded from code
// whose render matched MAME snapshots pixel for pixel and whose AY and sample
// writes matched MAME's. ROM headers come from romconv (./convert.sh ckong):
// without them the tests are skipped.
#if __has_include("../../src/machines/ckong/ckong_rom.h")
#define HAVE_ROM 1
#define ENABLE_CKONG
#include "../../src/emulation/lzma/LzmaDec.c"
#include "../../src/emulation/arena.cpp"
#include "../../src/emulation/blit.cpp"
#include "../../src/cpus/z80/Z80.c"
#define Z80_TABLES_INCLUDED
#include "../../src/emulation/z80_step.cpp"
#include "../../src/emulation/ay8910.cpp"
#include "../../src/machines/tileaddr.cpp"
#define private public
#define protected public
#include "../../src/machines/mappedZ80.cpp"
#include "../../src/machines/ckong/ckong_samples.cpp"
#include "../../src/machines/ckong/ckong.cpp"
#undef private
#undef protected
#include "../frame_trace.h"
#include "../audio_trace.h"
#endif

void setUp(void) {}
void tearDown(void) {}

#ifdef HAVE_ROM
static const int WIDTH = 224;
static Input input;
static uint16_t frame_buffer[WIDTH * 8];
static sprite_S sprites[128];
static unsigned char memory[RAMSIZE];
static ckong *machine;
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
  machine = new ckong();
  machine->init(&input, frame_buffer, sprites, memory);
  machine->reset();
  machine->start();
  machine->start();
  keys = 0;
}

// only the test writes memory: the CPU sits on a HALT, NMI off
static void bootHalted(void) {
  static const uint16_t PARK = 0x6bff;
  boot();
  machine->wrZ80(PARK, 0x76);
  machine->cpu[0].PC.W = PARK;
}

static void test_memory_map(void) {
  boot();
  const uint8_t *rom = machine->ckong_rom.data();
  TEST_ASSERT_EQUAL_HEX8(rom[0x0000], machine->rdZ80(0x0000));
  TEST_ASSERT_EQUAL_HEX8(rom[0x4fff], machine->rdZ80(0x4fff));
  TEST_ASSERT_EQUAL_HEX8(0x00, machine->rdZ80(0x5000));  // empty socket

  static const uint16_t RAM[] = {0x6000, 0x6bff, 0x8000, 0x83ff, 0x8800, 0x8bff,
                                 0x9000, 0x93ff, 0x9800, 0x9bff, 0x9c00, 0x9fdf};
  for (uint8_t i = 0; i < sizeof(RAM) / sizeof(RAM[0]); i++) {
    machine->wrZ80(RAM[i], 0x40 + i);
  }
  for (uint8_t i = 0; i < sizeof(RAM) / sizeof(RAM[0]); i++) {
    TEST_ASSERT_EQUAL_HEX8(0x40 + i, machine->rdZ80(RAM[i]));
  }

  machine->wrZ80(0x9405, 0x5a);  // video RAM mirror
  TEST_ASSERT_EQUAL_HEX8(0x5a, machine->rdZ80(0x9005));
  machine->wrZ80(0x9c65, 0xa5);  // color RAM without A5
  TEST_ASSERT_EQUAL_HEX8(0xa5, machine->rdZ80(0x9c45));
}

static uint8_t port(uint16_t addr, unsigned int k) {
  keys = k;
  const uint8_t v = machine->rdZ80(addr);
  keys = 0;
  return v;
}

static void test_inputs(void) {
  static const uint16_t P1 = 0xa000, P2 = 0xa800, DSW = 0xb000, SYSTEM = 0xb800;
  boot();
  TEST_ASSERT_EQUAL_HEX8(0x00, port(P1, 0));
  TEST_ASSERT_EQUAL_HEX8(0x00, port(P2, 0));
  TEST_ASSERT_EQUAL_HEX8(0x80, port(DSW, 0));  // 3 lives, 1 coin 1 credit, upright
  TEST_ASSERT_EQUAL_HEX8(0xff, port(SYSTEM, 0));
  TEST_ASSERT_EQUAL_HEX8(0x08, port(P1, BUTTON_FIRE));
  TEST_ASSERT_EQUAL_HEX8(0x10, port(P1, BUTTON_UP));
  TEST_ASSERT_EQUAL_HEX8(0x20, port(P1, BUTTON_DOWN));
  TEST_ASSERT_EQUAL_HEX8(0x40, port(P1, BUTTON_LEFT));
  TEST_ASSERT_EQUAL_HEX8(0x80, port(P1, BUTTON_RIGHT));
  TEST_ASSERT_EQUAL_HEX8(0x88, port(P1, BUTTON_RIGHT | BUTTON_FIRE));
  TEST_ASSERT_EQUAL_HEX8(0xfe, port(SYSTEM, BUTTON_COIN));
  TEST_ASSERT_EQUAL_HEX8(0xfb, port(SYSTEM, BUTTON_START));
}

static void test_ay(void) {
  boot();
  machine->outZ80(0x08, 7);
  machine->outZ80(0x09, 0x38);
  TEST_ASSERT_EQUAL_HEX8(0x38, machine->ay.read(7));
  TEST_ASSERT_EQUAL_HEX8(0x38, machine->inZ80(0x0c));
}

// written after run_frame(): on the screen only after the next one
static void test_snapshot(void) {
  bootHalted();
  machine->run_frame();
  machine->wrZ80(0x9000, 0x12);
  machine->wrZ80(0x9c00, 0x34);
  machine->wrZ80(0x9803, 0x56);
  machine->wrZ80(0x9881, 0x78);
  machine->wrZ80(0x8855, 0x9a);
  machine->wrZ80(0x98dd, 0x30);
  machine->prepare_frame();
  TEST_ASSERT_EQUAL_HEX8(0, machine->video.vram[0] | machine->video.color[0] |
                                machine->video.scroll[3] | machine->video.sprites[1] |
                                machine->video.big[0x55] | machine->video.bigCtrl[1]);
  machine->run_frame();
  machine->prepare_frame();
  TEST_ASSERT_EQUAL_HEX8(0x12, machine->video.vram[0]);
  TEST_ASSERT_EQUAL_HEX8(0x34, machine->video.color[0]);
  TEST_ASSERT_EQUAL_HEX8(0x56, machine->video.scroll[3]);
  TEST_ASSERT_EQUAL_HEX8(0x78, machine->video.sprites[1]);
  TEST_ASSERT_EQUAL_HEX8(0x9a, machine->video.big[0x55]);
  TEST_ASSERT_EQUAL_HEX8(0x30, machine->video.bigCtrl[1]);
}

// A made up sample ROM: page 1 = 1f 2e, end marker, page 2 = end marker
static void test_samples(void) {
  static uint8_t rom[0x2000];
  rom[32] = 0x1f;
  rom[33] = 0x2e;
  rom[34] = rom[64] = 0x70;

  CkongSamples s;
  s.init(rom);
  s.reset();
  s.setRate(256 - 64);  // one nibble is two samples
  s.setVolume(31);

  int16_t out[16] = {};
  s.mix(out, 16);
  for (int i = 0; i < 16; i++) {
    TEST_ASSERT_EQUAL_INT16(0, out[i]);  // silent until the first trigger
  }

  s.setTrigger(true, 1, 2);
  s.mix(out, 16);
  static const int8_t LEVELS[] = {1 - 7, 15 - 7, 2 - 7, 14 - 7, 0, 0, 0};
  for (int i = 0; i < 7; i++) {
    TEST_ASSERT_EQUAL_INT16(LEVELS[i] * GAIN, out[1 + 2 * i]);
    TEST_ASSERT_EQUAL_INT16(LEVELS[i] * GAIN, out[2 + 2 * i]);
  }

  // high to high does not restart, a new edge does
  memset(out, 0, sizeof(out));
  s.setTrigger(true, 1, 2);
  s.mix(out, 4);
  TEST_ASSERT_EQUAL_INT16(0, out[3]);
  s.setTrigger(false, 1, 2);
  s.setTrigger(true, 1, 2);
  s.mix(out, 4);
  TEST_ASSERT_EQUAL_INT16(LEVELS[0] * GAIN, out[1]);
}

static void test_boots(void) {
  static const int FRAMES = 600;
  boot();
  for (int f = 0; f < FRAMES; f++) {
    machine->run_frame();
  }
  TEST_ASSERT_TRUE(machine->game_started);
}

static uint32_t stateHash(bool play) {
  static const int FRAMES = 6000;
  boot();
  uint32_t seed = TRACE_SEED;
  for (int f = 0; f < FRAMES; f++) {
    keys = play ? traceKeys(f, seed) : 0;
    machine->run_frame();
  }
  keys = 0;

  uint32_t h = frameBytesHash(2166136261u, memory, sizeof(memory));
  for (int r = 0; r < Ay8910::REG_COUNT; r++) {
    const uint8_t v = machine->ay.read(r);
    h = frameBytesHash(h, &v, 1);
  }
  printf("ckong %d frames%s: 0x%08x\n", FRAMES, play ? " play" : "", h);
  return h;
}

static void test_attract_and_play(void) {
  TEST_ASSERT_EQUAL_HEX32(0x9a1db1d2, stateHash(false));
  TEST_ASSERT_EQUAL_HEX32(0xf99d4b2a, stateHash(true));
}

static void test_frames(void) {
  boot();
  checkFrames("ckong", machine, frame_buffer, keys, 0x17e00636);
}

// What the game never uses: tile flips, scroll, the big sprite flipped,
// wrapped and behind the sprites
static void forceVideo(machineBase *, int n) {
  uint32_t seed = TRACE_SEED + n;
  const auto next = [&seed]() -> uint8_t {
    seed = seed * 1664525u + 1013904223u;
    return seed >> 24;
  };

  machine->vblank.publish([&](ckong::VideoState &v) {
    memcpy(v.vram, memory + ckong::VRAM_OFS, sizeof(v.vram));
    for (uint8_t &b : v.color) b = next();
    for (uint8_t &b : v.big) b = next();
    for (uint8_t &b : v.scroll) b = next();
    for (uint8_t &b : v.sprites) b = next();
    for (uint8_t &b : v.bigCtrl) b = next();
  });
}

static void test_forced_frames(void) {
  boot();
  checkFrames("ckong forced", machine, frame_buffer, keys, 0x98c7a9b4, forceVideo);
}

static void test_audio(void) {
  boot();
  checkAudio("ckong", machine, keys, 0xae5e3dc9);
}

#ifdef LED_PIN
#include "../led_trace.h"

static void test_leds(void) {
  boot();
  checkLeds("ckong", machine, keys, ckong::MENU_LEDS, 0x98b4576d, 0x60af6217);
}
#endif
#endif

int main(int, char **) {
  UNITY_BEGIN();
#ifdef HAVE_ROM
  RUN_TEST(test_memory_map);
  RUN_TEST(test_inputs);
  RUN_TEST(test_ay);
  RUN_TEST(test_snapshot);
  RUN_TEST(test_samples);
  RUN_TEST(test_boots);
  RUN_TEST(test_attract_and_play);
  RUN_TEST(test_frames);
  RUN_TEST(test_forced_frames);
  RUN_TEST(test_audio);
#ifdef LED_PIN
  RUN_TEST(test_leds);
#endif
#endif
  return UNITY_END();
}
