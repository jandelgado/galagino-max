#include <stdio.h>
#include <string.h>
#include <unity.h>

// Jump Bug on the Galaxian board: memory map, protection, inputs, graphics
// bank and sound port as in MAME's driver. RAM, sound registers and frames
// hash to values recorded from code whose render (stars off) matched MAME
// snapshots and whose AY writes matched MAME's. ROM headers come from romconv
// (./convert.sh jumpbug): without them the tests are skipped.
#if __has_include("../../src/machines/jumpbug/jumpbug_rom.h")
#define HAVE_ROM 1
#define ENABLE_JUMPBUG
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
#include "../../src/machines/galaxianboard/galaxian_board.cpp"
#include "../../src/machines/galaxianboard/galaxian_stars.cpp"
#include "../../src/machines/jumpbug/jumpbug.cpp"
#undef private
#undef protected
#include "../frame_trace.h"
#include "../ay_state.h"
#endif

void setUp(void) {}
void tearDown(void) {}

#ifdef HAVE_ROM
static const int WIDTH = 224;
static Input input;
static uint16_t frame_buffer[WIDTH * 8];
static sprite_S sprites[128];
static unsigned char memory[RAMSIZE];
static jumpbug *machine;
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
  machine = new jumpbug();
  machine->init(&input, frame_buffer, sprites, memory);
  machine->reset();
  machine->start();
  machine->start();
  keys = 0;
}

// only the test writes memory: the CPU sits on a HALT, NMI off
static void bootHalted(void) {
  static const uint16_t PARK = 0x47ff;
  boot();
  machine->wrZ80(PARK, 0x76);
  machine->cpu[0].PC.W = PARK;
}

static void showFrame(void) {
  machine->run_frame();
  machine->prepare_frame();
}

static void test_memory_map(void) {
  boot();
  const uint8_t *rom = machine->jumpbug_rom.data();
  TEST_ASSERT_EQUAL_HEX8(rom[0x0000], machine->rdZ80(0x0000));
  TEST_ASSERT_EQUAL_HEX8(rom[0x3fff], machine->rdZ80(0x3fff));
  TEST_ASSERT_EQUAL_HEX8(rom[0x4000], machine->rdZ80(0x8000));
  TEST_ASSERT_EQUAL_HEX8(rom[0x67ff], machine->rdZ80(0xa7ff));
  TEST_ASSERT_EQUAL_HEX8(0xff, machine->rdZ80(0xa800));
  machine->wrZ80(0x4c05, 0x5a);  // video RAM mirror
  TEST_ASSERT_EQUAL_HEX8(0x5a, machine->rdZ80(0x4805));
  machine->wrZ80(0x5740, 0xa5);  // object RAM mirror
  TEST_ASSERT_EQUAL_HEX8(0xa5, machine->rdZ80(0x5040));
}

static void test_protection(void) {
  boot();
  TEST_ASSERT_EQUAL_HEX8(0x4f, machine->rdZ80(0xb114));
  TEST_ASSERT_EQUAL_HEX8(0xd3, machine->rdZ80(0xb118));
  TEST_ASSERT_EQUAL_HEX8(0xcf, machine->rdZ80(0xb214));
  TEST_ASSERT_EQUAL_HEX8(0x02, machine->rdZ80(0xb235));
  TEST_ASSERT_EQUAL_HEX8(0xff, machine->rdZ80(0xb311));
  TEST_ASSERT_EQUAL_HEX8(0xff, machine->rdZ80(0xb000));
  TEST_ASSERT_EQUAL_HEX8(0xff, machine->rdZ80(0xbfff));
}

static uint8_t port(uint16_t addr, unsigned int k) {
  keys = k;
  const uint8_t v = machine->rdZ80(addr);
  keys = 0;
  return v;
}

static void test_inputs(void) {
  static const uint16_t IN0 = 0x6000, IN1 = 0x6800, IN2 = 0x7000;
  boot();
  TEST_ASSERT_EQUAL_HEX8(0x00, port(IN0, 0));
  TEST_ASSERT_EQUAL_HEX8(0x00, port(IN1, 0));  // easy
  TEST_ASSERT_EQUAL_HEX8(0x01, port(IN2, 0));  // 3 lives, 1 coin 1 credit
  TEST_ASSERT_EQUAL_HEX8(0x01, port(IN0, BUTTON_COIN));
  TEST_ASSERT_EQUAL_HEX8(0x04, port(IN0, BUTTON_LEFT));
  TEST_ASSERT_EQUAL_HEX8(0x08, port(IN0, BUTTON_RIGHT));
  TEST_ASSERT_EQUAL_HEX8(0x10, port(IN0, BUTTON_FIRE));
  TEST_ASSERT_EQUAL_HEX8(0x40, port(IN0, BUTTON_DOWN));
  TEST_ASSERT_EQUAL_HEX8(0x80, port(IN0, BUTTON_UP));
  TEST_ASSERT_EQUAL_HEX8(0x01, port(IN1, BUTTON_START));

  const unsigned int all = BUTTON_COIN | BUTTON_START | BUTTON_FIRE | BUTTON_UP;
  TEST_ASSERT_EQUAL_HEX8(0x91, port(IN0, all));
  TEST_ASSERT_EQUAL_HEX8(0x01, port(IN1, all));
  TEST_ASSERT_EQUAL_HEX8(0x91, port(0x67ff, all));  // mirror
}

static const uint16_t GFX_BANK = 0x6002, SPRITE0 = 0x5040;

// MAME jumpbug_extend_tile_info / jumpbug_extend_sprite_info
static void test_graphics_bank(void) {
  static const uint8_t TILE = 0x85, SPRITE = 0x25;
  bootHalted();
  const uint8_t sprite[4] = {0x80, SPRITE, 0x01, 0x50};
  for (int i = 0; i < 4; i++) {
    machine->wrZ80(SPRITE0 + i, sprite[i]);
  }

  for (int bits = 0; bits < 16; bits++) {
    const int g0 = bits & 1, g1 = bits >> 1 & 1, g2 = bits >> 2 & 1, g4 = bits >> 3 & 1;
    machine->wrZ80(GFX_BANK + 0, g0);
    machine->wrZ80(GFX_BANK + 1, g1);
    machine->wrZ80(GFX_BANK + 2, g2);
    machine->wrZ80(GFX_BANK + 4, g4);
    showFrame();

    const int tile = g2 ? TILE + 128 + (g0 << 6) + (g1 << 7) + (!g4 << 8) : TILE;
    const int code = g2 ? SPRITE + 32 + (g0 << 4) + (g1 << 5) + (!g4 << 6) : SPRITE;
    const uint16_t bank = machine->tileBank;
    TEST_ASSERT_EQUAL_HEX16(tile, bank ? (TILE & 0x3f) | bank : TILE);
    TEST_ASSERT_EQUAL(1, machine->active_sprites);
    TEST_ASSERT_EQUAL_HEX8(code, machine->sprite[0].code);
  }
}

// what the CPU writes after the vblank shows only after the next one
static void test_snapshot(void) {
  static const uint8_t MARK = 0x33, SCROLL = 0x15;
  bootHalted();
  showFrame();

  machine->wrZ80(0x4805, MARK);
  machine->wrZ80(0x5000, SCROLL);
  machine->wrZ80(SPRITE0 + 3, 0x50);
  machine->wrZ80(SPRITE0 + 0, 0x80);
  machine->wrZ80(GFX_BANK + 2, 1);
  machine->wrZ80(GFX_BANK + 4, 1);
  machine->prepare_frame();
  TEST_ASSERT_NOT_EQUAL(MARK, machine->board.vram[5]);
  TEST_ASSERT_NOT_EQUAL(SCROLL, machine->board.attr[0]);
  TEST_ASSERT_EQUAL(0, machine->active_sprites);
  TEST_ASSERT_EQUAL_HEX16(0, machine->tileBank);

  showFrame();
  TEST_ASSERT_EQUAL_HEX8(MARK, machine->board.vram[5]);
  TEST_ASSERT_EQUAL_HEX8(SCROLL, machine->board.attr[0]);
  TEST_ASSERT_EQUAL(1, machine->active_sprites);
  TEST_ASSERT_EQUAL_HEX16(0x100, machine->tileBank);
}

static int litPixels(int firstRow, int lastRow) {
  int lit = 0;
  for (int row = firstRow; row <= lastRow; row++) {
    memset(frame_buffer, 0, sizeof(frame_buffer));
    machine->render_row(row);
    for (uint16_t p : frame_buffer) {
      lit += p != 0;
    }
  }
  return lit;
}

// MAME draws stars up to native x 231: none in the status lines 248-271
static void test_stars_end_at_status(void) {
  static const uint8_t BLANK = 0x5e;  // the game's empty tile
  bootHalted();
  for (int i = 0; i < 0x400; i++) {
    machine->wrZ80(0x4800 + i, BLANK);
  }
  showFrame();
  TEST_ASSERT_EQUAL(0, litPixels(0, 35));  // stars off

  machine->wrZ80(0x7004, 0x01);
  for (int f = 0; f < 288; f++) {
    showFrame();
    TEST_ASSERT_GREATER_THAN(0, litPixels(2, 30));
    TEST_ASSERT_EQUAL(0, litPixels(31, 35));
  }

  machine->wrZ80(0x7004, 0x08);  // the game's other value: bit 0 counts
  showFrame();
  TEST_ASSERT_EQUAL(0, litPixels(0, 35));
}

static void test_ay(void) {
  boot();
  machine->wrZ80(0x5900, 0x07);
  machine->wrZ80(0x5800, 0x38);
  TEST_ASSERT_EQUAL_HEX8(0x38, machine->ay[0].read(7));
  machine->wrZ80(0x5900, 0x17);  // not this chip's address
  machine->wrZ80(0x5800, 0x55);
  TEST_ASSERT_EQUAL_HEX8(0x38, machine->ay[0].read(7));
}

static void test_boots(void) {
  static const int FRAMES = 200;
  boot();
  TEST_ASSERT_FALSE(machine->game_started);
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

  uint8_t ayRegs[SOUNDREGS_SIZE];
  aySoundregs(machine->ay, ayRegs, WITH_PORTS);
  uint32_t h = frameBytesHash(2166136261u, memory, sizeof(memory));
  h = frameBytesHash(h, ayRegs, sizeof(ayRegs));
  printf("jumpbug %d frames%s: 0x%08x\n", FRAMES, play ? " play" : "", h);
  return h;
}

static void test_attract_and_play(void) {
  TEST_ASSERT_EQUAL_HEX32(0x79bf9f12, stateHash(false));
  TEST_ASSERT_EQUAL_HEX32(0x8b08aae9, stateHash(true));
}

// the scenes with banked graphics come late: every tile and sprite of all
// 8 blocks, one block a frame
static void forceBank(machineBase *, int n) {
  machine->vblank.publish([n](jumpbug::VideoState &v) {
    for (int i = 0; i < 0x400; i++) {
      v.vram[i] = 0x80 + i % 64;
    }
    for (int s = 0; s < 8; s++) {
      uint8_t *spr = v.objram + 0x40 + 4 * s;
      spr[0] = 40 + 22 * s;
      spr[1] = 0x20 + (n / 8 * 8 + s) % 16;
      spr[2] = s;
      spr[3] = 30 + 24 * s;
    }
    v.gfxBank[0] = n & 1;
    v.gfxBank[1] = n >> 1 & 1;
    v.gfxBank[2] = 1;
    v.gfxBank[4] = n >> 2 & 1;
  });
}

static void test_frames(void) {
  boot();
  checkFrames("jumpbug", machine, frame_buffer, keys, 0x7e63d0c4);
  boot();
  checkFrames("jumpbug banks", machine, frame_buffer, keys, 0xc0478c06, forceBank);
}

#ifdef LED_PIN
#include "../led_trace.h"

static void test_leds(void) {
  boot();
  checkLeds("jumpbug", machine, keys, jumpbug::MENU_LEDS, 0xb7239de1, 0x81cc3a97);
}
#endif
#endif

int main(int, char **) {
  UNITY_BEGIN();
#ifdef HAVE_ROM
  RUN_TEST(test_memory_map);
  RUN_TEST(test_protection);
  RUN_TEST(test_inputs);
  RUN_TEST(test_graphics_bank);
  RUN_TEST(test_snapshot);
  RUN_TEST(test_stars_end_at_status);
  RUN_TEST(test_ay);
  RUN_TEST(test_boots);
  RUN_TEST(test_attract_and_play);
  RUN_TEST(test_frames);
#ifdef LED_PIN
  RUN_TEST(test_leds);
#endif
#endif
  return UNITY_END();
}
