#include <stdint.h>
#include <stdio.h>
#include <string.h>
#include <unity.h>

// Boots System 1 sets on the host and checks that CPU wait loops are
// skipped, not stepped, without changing anything the game does: RAM, both
// CPUs and the sound output hash to the values recorded with every
// instruction stepped. ROM headers come from romconv; without them the
// test is skipped.
#if __has_include("../../src/machines/swat/swat_main_rom.h") && \
    __has_include("../../src/machines/starjack/starjack_main_rom.h") && \
    __has_include("../../src/machines/wboy/wboy_main_rom.h") && \
    __has_include("../../src/machines/choplift/choplift_main_rom.h") && \
    __has_include("../../src/machines/regulus/regulus_main_rom.h") && \
    __has_include("../../src/machines/pitfall2/pitfall2_main_rom.h")
#define HAVE_ROM 1
#define ENABLE_SWAT
#define ENABLE_STARJACK
#define ENABLE_WBOY
#define ENABLE_CHOPLIFT
#define ENABLE_REGULUS
#define ENABLE_PITFALL2

#include "../../src/machines/system1/system1_collision.cpp"  // before Z80.h: its `word` macro
#include "../../src/emulation/lzma/LzmaDec.c"
#include "../../src/emulation/arena.cpp"
#include "../../src/cpus/z80/Z80.c"
#include "../../src/emulation/sn76489.cpp"

// counts the instructions the machine steps
static uint32_t stepped;
static void countedStep(Z80 *z) {
  stepped++;
  StepZ80(z);
}
#define private public
#define protected public
#define StepZ80 countedStep
#include "../../src/machines/mappedZ80.cpp"
#include "../../src/machines/system1/system1.cpp"
#undef StepZ80
#include "../../src/machines/swat/swat.cpp"
#include "../../src/machines/starjack/starjack.cpp"
#include "../../src/machines/wboy/wboy.cpp"
#include "../../src/machines/choplift/choplift.cpp"
#include "../../src/machines/regulus/regulus.cpp"
#include "../../src/machines/pitfall2/pitfall2.cpp"
#undef private
#undef protected

static system1 *machine;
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

static Input input;
static unsigned short frame_buffer[256 * 8];
static sprite_S sprite_buf[128];
static unsigned char memory[RAMSIZE];

// FNV-1a
static uint32_t hash(uint32_t h, const void *p, uint32_t n) {
  const uint8_t *b = (const uint8_t *)p;
  for (uint32_t i = 0; i < n; i++) {
    h = (h ^ b[i]) * 16777619u;
  }
  return h;
}

static const int FRAMES = 3000, WINDOW = 2400;  // attract, coin, start, play

// Runs FRAMES frames from cold boot with a coin, a start and stick input;
// returns the hash of what the game did, `perFrame` = instructions of both
// CPUs stepped per frame over the last WINDOW frames (stepping all: 8580).
template <class M> static uint32_t run(const ArenaPlan *plan, uint32_t &perFrame) {
  delete machine;
  machine = nullptr;
  Arena::reserve(plan);
  machine = new M();
  machine->init(&input, frame_buffer, sprite_buf, memory);
  machine->reset();
  machine->start();
  machine->start();

  uint32_t h = 2166136261u;
  for (int f = 0; f < FRAMES; f++) {
    if (f == FRAMES - WINDOW) {
      stepped = 0;
    }
    keys = f % 600 >= 300 && f % 600 < 310 ? BUTTON_COIN : 0;
    keys |= f % 600 >= 400 && f % 600 < 410 ? BUTTON_START : 0;
    keys |= f >= 500 && f % 40 < 20 ? BUTTON_FIRE : 0;
    keys |= f >= 500 && f % 90 < 45 ? BUTTON_LEFT : 0;
    machine->run_frame();

    for (int c = 0; c < 6; c++) {  // Audio::transmit: 6 chunks of 64 per frame
      int16_t out[64];
      machine->renderAudio(out, 64);
      h = hash(h, out, sizeof(out));
    }
  }
  keys = 0;
  perFrame = stepped / WINDOW;

  for (int c = 0; c < 2; c++) {
    const Z80 &z = machine->cpu[c];
    h = hash(h, &z, offsetof(Z80, R) + 1);
    h = hash(h, &z.ICount, sizeof(z.ICount));
  }
  h = hash(h, memory, system1::RAM_END);
  if (machine->vramPages) {
    h = hash(h, machine->vramPages, system1::PAGED_VRAM_BYTES);
  }
  return h;
}

template <class M>
static void check(const char *game, const ArenaPlan *plan, uint32_t expectHash, uint32_t maxPerFrame) {
  uint32_t perFrame;
  const uint32_t h = run<M>(plan, perFrame);
  printf("%s: hash 0x%08x, %u instructions per frame\n", game, h, perFrame);
  TEST_ASSERT_EQUAL_HEX32(expectHash, h);
  TEST_ASSERT_LESS_THAN_UINT32(maxPerFrame, perFrame);
}

void test_swat(void) { check<swat>("swat", &swat_arena_plan, 0xe532c260, 9000); }
void test_starjack(void) { check<starjack>("starjack", &starjack_arena_plan, 0x46bce1cc, 9000); }
void test_wboy(void) { check<wboy>("wboy", &wboy_arena_plan, 0x5c08989a, 9000); }
void test_choplift(void) { check<choplift>("choplift", &choplift_arena_plan, 0xf48c7890, 9000); }
void test_regulus(void) { check<regulus>("regulus", &regulus_arena_plan, 0x5a42ed62, 9000); }
void test_pitfall2(void) { check<pitfall2>("pitfall2", &pitfall2_arena_plan, 0x3bc78b62, 9000); }
#endif

void setUp(void) {}
void tearDown(void) {}

int main(int, char **) {
  UNITY_BEGIN();
#ifdef HAVE_ROM
  Arena::init();
  RUN_TEST(test_swat);
  RUN_TEST(test_starjack);
  RUN_TEST(test_wboy);
  RUN_TEST(test_choplift);
  RUN_TEST(test_regulus);
  RUN_TEST(test_pitfall2);
#endif
  return UNITY_END();
}
