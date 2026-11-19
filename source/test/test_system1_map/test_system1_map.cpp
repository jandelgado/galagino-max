#include <stdint.h>
#include <stdio.h>
#include <string.h>
#include <unity.h>

// The Sega System 1 / 2 boards with their ROM and RAM served by the shared
// memory map (mappedZ80): every game must do exactly what it did with the
// board's own address decoding. RAM, palette, both CPUs and the sound
// output hash to the values recorded with the old handlers, in attract and
// with coin, start, stick and fire input. ROM headers come from romconv;
// without them the tests are skipped.
#if __has_include("../../src/machines/starjack/starjack_main_rom.h") && \
    __has_include("../../src/machines/regulus/regulus_main_rom.h") && \
    __has_include("../../src/machines/upndown/upndown_main_rom.h") && \
    __has_include("../../src/machines/raflesia/raflesia_main_rom.h") && \
    __has_include("../../src/machines/swat/swat_main_rom.h") && \
    __has_include("../../src/machines/flicky/flicky_main_rom.h") && \
    __has_include("../../src/machines/pitfall2/pitfall2_main_rom.h") && \
    __has_include("../../src/machines/mrviking/mrviking_main_rom.h") && \
    __has_include("../../src/machines/imsorry/imsorry_main_rom.h") && \
    __has_include("../../src/machines/wboy/wboy_main_rom.h") && \
    __has_include("../../src/machines/fourdwarrio/fourdwarrio_main_rom.h") && \
    __has_include("../../src/machines/hvymetal/hvymetal_main_rom.h") && \
    __has_include("../../src/machines/gardia/gardia_main_rom.h") && \
    __has_include("../../src/machines/choplift/choplift_main_rom.h") && \
    __has_include("../../src/machines/tokisens/tokisens_main_rom.h")
#define HAVE_ROM 1
#define ENABLE_STARJACK
#define ENABLE_REGULUS
#define ENABLE_UPNDOWN
#define ENABLE_RAFLESIA
#define ENABLE_SWAT
#define ENABLE_FLICKY
#define ENABLE_PITFALL2
#define ENABLE_MRVIKING
#define ENABLE_IMSORRY
#define ENABLE_WBOY
#define ENABLE_FOURDWARRIO
#define ENABLE_HVYMETAL
#define ENABLE_GARDIA
#define ENABLE_CHOPLIFT
#define ENABLE_TOKISENS

#include "../../src/machines/system1/system1_collision.cpp"  // before Z80.h: its `word` macro
#include "../../src/emulation/lzma/LzmaDec.c"
#include "../../src/emulation/arena.cpp"
#include "../../src/cpus/z80/Z80.c"
#include "../../src/emulation/sn76489.cpp"
#define private public
#define protected public
#include "../../src/machines/mappedZ80.cpp"
#include "../../src/machines/system1/system1.cpp"
#include "../../src/machines/starjack/starjack.cpp"
#include "../../src/machines/regulus/regulus.cpp"
#include "../../src/machines/upndown/upndown.cpp"
#include "../../src/machines/raflesia/raflesia.cpp"
#include "../../src/machines/swat/swat.cpp"
#include "../../src/machines/flicky/flicky.cpp"
#include "../../src/machines/pitfall2/pitfall2.cpp"
#include "../../src/machines/mrviking/mrviking.cpp"
#include "../../src/machines/imsorry/imsorry.cpp"
#include "../../src/machines/wboy/wboy.cpp"
#include "../../src/machines/fourdwarrio/fourdwarrio.cpp"
#include "../../src/machines/hvymetal/hvymetal.cpp"
#include "../../src/machines/gardia/gardia.cpp"
#include "../../src/machines/choplift/choplift.cpp"
#include "../../src/machines/tokisens/tokisens.cpp"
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

static const int ATTRACT = 3000, PLAY = 6000;

// FNV-1a
static uint32_t hash(uint32_t h, const void *p, uint32_t n) {
  const uint8_t *b = (const uint8_t *)p;
  for (uint32_t i = 0; i < n; i++) {
    h = (h ^ b[i]) * 16777619u;
  }
  return h;
}

// the machine's lifecycle as emulation_start() runs it
template <class M> static void boot(const ArenaPlan *plan) {
  delete machine;
  machine = nullptr;
  Arena::reserve(plan);
  machine = new M();
  machine->init(&input, frame_buffer, sprite_buf, memory);
  machine->reset();
  machine->start();
  machine->start();
}

// what the game did in `frames` frames from cold boot: sound output, both
// CPUs, RAM, palette, paged VRAM
template <class M> static uint32_t run(const ArenaPlan *plan, int frames, bool play) {
  boot<M>(plan);
  uint32_t h = 2166136261u;
  uint32_t seed = 3;
  for (int f = 0; f < frames; f++) {
    keys = 0;
    if (play) {
      seed = seed * 1664525u + 1013904223u;
      static const unsigned int dirs[4] = {BUTTON_UP, BUTTON_DOWN, BUTTON_LEFT, BUTTON_RIGHT};
      keys = f % 1200 >= 300 && f % 1200 < 310 ? BUTTON_COIN : 0;
      keys |= f % 1200 >= 400 && f % 1200 < 410 ? BUTTON_START : 0;
      keys |= f % 1200 > 500 ? dirs[(seed >> 20) & 3] : 0;
      keys |= f % 1200 > 500 && ((seed >> 24) & 3) == 0 ? BUTTON_FIRE : 0;
    }
    machine->run_frame();

    for (int c = 0; c < 6; c++) {  // Audio::transmit: 6 chunks of 64 per frame
      int16_t out[64];
      machine->renderAudio(out, 64);
      h = hash(h, out, sizeof(out));
    }
  }
  keys = 0;

  for (int c = 0; c < 2; c++) {
    const Z80 &z = machine->cpu[c];
    h = hash(h, &z, offsetof(Z80, R) + 1);
    h = hash(h, &z.ICount, sizeof(z.ICount));
  }
  h = hash(h, memory, system1::RAM_END);
  h = hash(h, machine->palette, sizeof(machine->palette));
  if (machine->vramPages) {
    h = hash(h, machine->vramPages, system1::PAGED_VRAM_BYTES);
  }
  return h;
}

template <class M>
static void check(const char *game, const ArenaPlan *plan, int frames, bool play, uint32_t expect) {
  const uint32_t h = run<M>(plan, frames, play);
  printf("%s %d frames%s: hash 0x%08x, started %d\n", game, frames, play ? " play" : "", h,
         machine->game_started);
#ifndef MAP_PROBE
  TEST_ASSERT_EQUAL_HEX32(expect, h);
  TEST_ASSERT_TRUE(machine->game_started);
#endif
}

static void test_starjack(void) {
  check<starjack>("starjack", &starjack_arena_plan, ATTRACT, false, 0x9b83ebdc);
  check<starjack>("starjack", &starjack_arena_plan, PLAY, true, 0xdc2034be);
}

static void test_regulus(void) {
  check<regulus>("regulus", &regulus_arena_plan, ATTRACT, false, 0x0050b1e4);
  check<regulus>("regulus", &regulus_arena_plan, PLAY, true, 0x4771107a);
}

static void test_upndown(void) {
  check<upndown>("upndown", &upndown_arena_plan, ATTRACT, false, 0xdc6bb84e);
  check<upndown>("upndown", &upndown_arena_plan, PLAY, true, 0xa4c6a81e);
}

static void test_raflesia(void) {
  check<raflesia>("raflesia", &raflesia_arena_plan, ATTRACT, false, 0x0c44c755);
  check<raflesia>("raflesia", &raflesia_arena_plan, PLAY, true, 0x0ab66741);
}

static void test_swat(void) {
  check<swat>("swat", &swat_arena_plan, ATTRACT, false, 0x2cc37ade);
  check<swat>("swat", &swat_arena_plan, PLAY, true, 0xcca857e8);
}

static void test_flicky(void) {
  check<flicky>("flicky", &flicky_arena_plan, ATTRACT, false, 0x640e50a7);
  check<flicky>("flicky", &flicky_arena_plan, PLAY, true, 0xa87548b9);
}

static void test_pitfall2(void) {
  check<pitfall2>("pitfall2", &pitfall2_arena_plan, ATTRACT, false, 0x09876e0e);
  check<pitfall2>("pitfall2", &pitfall2_arena_plan, PLAY, true, 0x000946c8);
}

static void test_mrviking(void) {
  check<mrviking>("mrviking", &mrviking_arena_plan, ATTRACT, false, 0x65095f12);
  check<mrviking>("mrviking", &mrviking_arena_plan, PLAY, true, 0xe892a903);
}

static void test_imsorry(void) {
  check<imsorry>("imsorry", &imsorry_arena_plan, ATTRACT, false, 0x4e221a4b);
  check<imsorry>("imsorry", &imsorry_arena_plan, PLAY, true, 0x225ad813);
}

static void test_wboy(void) {
  check<wboy>("wboy", &wboy_arena_plan, ATTRACT, false, 0xe2086903);
  check<wboy>("wboy", &wboy_arena_plan, PLAY, true, 0x724efd1a);
}

static void test_fourdwarrio(void) {
  check<fourdwarrio>("fourdwarrio", &fourdwarrio_arena_plan, ATTRACT, false, 0x100a0a56);
  check<fourdwarrio>("fourdwarrio", &fourdwarrio_arena_plan, PLAY, true, 0x39105437);
}

static void test_hvymetal(void) {
  check<hvymetal>("hvymetal", &hvymetal_arena_plan, ATTRACT, false, 0xcc4718ad);
  check<hvymetal>("hvymetal", &hvymetal_arena_plan, PLAY, true, 0xe014d367);
}

static void test_gardia(void) {
  check<gardia>("gardia", &gardia_arena_plan, ATTRACT, false, 0xa201f21d);
  check<gardia>("gardia", &gardia_arena_plan, PLAY, true, 0xc41f57d9);
}

static void test_choplift(void) {
  check<choplift>("choplift", &choplift_arena_plan, ATTRACT, false, 0xfb242d3e);
  check<choplift>("choplift", &choplift_arena_plan, PLAY, true, 0xfd675471);
}

static void test_tokisens(void) {
  check<tokisens>("tokisens", &tokisens_arena_plan, ATTRACT, false, 0xc4cd3748);
  check<tokisens>("tokisens", &tokisens_arena_plan, PLAY, true, 0x3da4752b);
}

#ifdef LED_PIN
#include "../led_trace.h"

// LED colors per frame and menu colors, recorded before the LED helpers
static void test_leds(void) {
  boot<starjack>(&starjack_arena_plan);
  checkLeds("starjack", machine, keys, starjack::MENU_LEDS, 0x4ecf9949, 0x2d25882a);
  boot<regulus>(&regulus_arena_plan);
  checkLeds("regulus", machine, keys, regulus::MENU_LEDS, 0x8bc18d29, 0x481638a1);
  boot<upndown>(&upndown_arena_plan);
  checkLeds("upndown", machine, keys, upndown::MENU_LEDS, 0x3126495b, 0x808e4f88);
  boot<raflesia>(&raflesia_arena_plan);
  checkLeds("raflesia", machine, keys, raflesia::MENU_LEDS, 0x48daa4dd, 0x61d53d92);
  boot<swat>(&swat_arena_plan);
  checkLeds("swat", machine, keys, swat::MENU_LEDS, 0x28c72fbb, 0xf4e934e8);
  boot<flicky>(&flicky_arena_plan);
  checkLeds("flicky", machine, keys, flicky::MENU_LEDS, 0xf952a028, 0xcf73de3b);
  boot<pitfall2>(&pitfall2_arena_plan);
  checkLeds("pitfall2", machine, keys, pitfall2::MENU_LEDS, 0x5253ebdd, 0xd9bbd196);
  boot<mrviking>(&mrviking_arena_plan);
  checkLeds("mrviking", machine, keys, mrviking::MENU_LEDS, 0xa446ac60, 0x428d23f7);
  boot<imsorry>(&imsorry_arena_plan);
  checkLeds("imsorry", machine, keys, imsorry::MENU_LEDS, 0x0b2a6eb1, 0xec2a7831);
  boot<wboy>(&wboy_arena_plan);
  checkLeds("wboy", machine, keys, wboy::MENU_LEDS, 0xaa71fc95, 0xb5e15eb0);
  boot<fourdwarrio>(&fourdwarrio_arena_plan);
  checkLeds("fourdwarrio", machine, keys, fourdwarrio::MENU_LEDS, 0x89c14cf2, 0x066a47b3);
  boot<hvymetal>(&hvymetal_arena_plan);
  checkLeds("hvymetal", machine, keys, hvymetal::MENU_LEDS, 0x4d9b8359, 0xe8d5cd01);
  boot<gardia>(&gardia_arena_plan);
  checkLeds("gardia", machine, keys, gardia::MENU_LEDS, 0x76463131, 0xcefaaa20);
  boot<choplift>(&choplift_arena_plan);
  checkLeds("choplift", machine, keys, choplift::MENU_LEDS, 0x1b1e5aa2, 0x2aeea461);
  boot<tokisens>(&tokisens_arena_plan);
  checkLeds("tokisens", machine, keys, tokisens::MENU_LEDS, 0x2ed87183, 0x6da573bf);
}
#endif
#endif

void setUp(void) {}
void tearDown(void) {}

int main(int, char **) {
  UNITY_BEGIN();
#ifdef HAVE_ROM
  Arena::init();
  RUN_TEST(test_starjack);
  RUN_TEST(test_regulus);
  RUN_TEST(test_upndown);
  RUN_TEST(test_raflesia);
  RUN_TEST(test_swat);
  RUN_TEST(test_flicky);
  RUN_TEST(test_pitfall2);
  RUN_TEST(test_mrviking);
  RUN_TEST(test_imsorry);
  RUN_TEST(test_wboy);
  RUN_TEST(test_fourdwarrio);
  RUN_TEST(test_hvymetal);
  RUN_TEST(test_gardia);
  RUN_TEST(test_choplift);
  RUN_TEST(test_tokisens);
#ifdef LED_PIN
  RUN_TEST(test_leds);
#endif
#endif
  return UNITY_END();
}
