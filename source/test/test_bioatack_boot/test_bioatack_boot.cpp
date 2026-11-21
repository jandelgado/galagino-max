#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unity.h>

// Boots the Bio Attack ROM (bioatack) on the host through the elevator
// machine class (Taito SJ board without MCU): inputs, ROM bounds, coin
// and start. ROM headers come from romconv (./convert.sh bioatack);
// without them the test is skipped.
#if __has_include("../../src/machines/bioatack/bioatack_main_rom.h")
#define HAVE_ROM 1
#define ENABLE_BIOATACK
#define Z80_TABLES_INCLUDED
#include "../../src/emulation/lzma/LzmaDec.c"
#include "../../src/emulation/arena.cpp"
#include "../../src/cpus/z80/Z80.c"
#include "../../src/emulation/z80_step.cpp"
#include "../../src/emulation/ay8910.cpp"
#define private public
#define protected public
#include "../../src/machines/mappedZ80.cpp"
#include "../../src/machines/elevator/elevator.cpp"
#include "../../src/machines/bioatack/bioatack.cpp"
#undef private
#undef protected
#endif

void setUp(void) {}
void tearDown(void) {}

#ifdef HAVE_ROM
static unsigned int keys;
unsigned int Input::buttons_get(void) { return keys; }
bool Input::demoSoundsOff(void) { return false; }

static bioatack *machine;
static uint32_t frame;
static const uint32_t COIN_FRAME = 599, START_FRAME = 799;   // MAME probe: 600-604, 800-804

extern "C" {
unsigned char OpZ80_INL(unsigned short a) { return machine->opZ80(a); }
unsigned char OpPrefixZ80_INL(unsigned short a) { return machine->opZ80(a); }
unsigned char RdZ80(unsigned short a) { return machine->rdZ80(a); }
void WrZ80(unsigned short a, unsigned char v) { machine->wrZ80(a, v); }
unsigned char InZ80(unsigned short p) { return machine->inZ80(p); }
void OutZ80(unsigned short p, unsigned char v) { machine->outZ80(p, v); }
void PatchZ80(Z80 *) {}
word LoopZ80(Z80 *) { return INT_NONE; }
}

static Input input;
static unsigned short frame_buffer[240 * 8];
static sprite_S sprites[128];
static unsigned char memory[RAMSIZE];

static void boot(void) {
  static bool booted = false;
  if (booted) {
    return;
  }
  booted = true;
  Arena::init();
  machine = new bioatack();
  machine->init(&input, frame_buffer, sprites, memory);
  machine->reset();
  machine->start();
  machine->start();
}

// credit counter (MAME bioatack: $804d 0 -> 1 on a coin, 0 after start)
static const uint16_t CREDITS = 0x004d;

static void runTo(uint32_t f) {
  while (frame < f) {
    keys = 0;
    if (frame >= COIN_FRAME && frame < COIN_FRAME + 5) {
      keys = BUTTON_COIN;
    }
    if (frame >= START_FRAME && frame < START_FRAME + 5) {
      keys = BUTTON_START;
    }
    machine->run_frame();
    frame++;
    machine->dac_rd = machine->dac_wr;
  }
  keys = 0;
}

static uint32_t nonZero(const uint8_t *p, uint32_t n) {
  uint32_t c = 0;
  for (uint32_t i = 0; i < n; i++) {
    c += p[i] != 0;
  }
  return c;
}

// attract: tiles drawn, gfx copied to character RAM, palette set
static void test_boots_to_attract(void) {
  boot();
  runTo(500);
  const uint32_t tileBytes = nonZero(&memory[elevator::VRAM_OFS + 0x400], 0xc00);
  const uint32_t charBytes = nonZero(machine->charram, elevator::CHARRAM_SIZE);
  const uint32_t palBytes = nonZero(&memory[elevator::PAL_OFS], elevator::PAL_SIZE);
  printf("tilemaps %u, charram %u, palette %u\n", tileBytes, charBytes, palBytes);
  TEST_ASSERT_TRUE(machine->game_started);
  TEST_ASSERT_GREATER_THAN_UINT32(100, tileBytes);
  TEST_ASSERT_GREATER_THAN_UINT32(1000, charBytes);
  TEST_ASSERT_GREATER_THAN_UINT32(10, palBytes);
}

// MAME bioatack: player 1 on IN0 (d408), 8-way, BUTTON1 b4; IN1 cocktail
static void test_inputs_map(void) {
  boot();
  static const struct { unsigned int key; uint8_t in0; } MAP[] = {
      {BUTTON_LEFT, 0xfe}, {BUTTON_RIGHT, 0xfd}, {BUTTON_DOWN, 0xfb}, {BUTTON_UP, 0xf7},
      {BUTTON_FIRE, 0xef}, {BUTTON_UP | BUTTON_LEFT, 0xf6}, {BUTTON_DOWN | BUTTON_RIGHT, 0xf9},
      {BUTTON_FIRE | BUTTON_UP, 0xe7}};
  for (const auto &m : MAP) {
    keys = m.key;
    TEST_ASSERT_EQUAL_HEX8(m.in0, machine->rdMain(0xd408));
    TEST_ASSERT_EQUAL_HEX8(0xff, machine->rdMain(0xd409));
  }
  keys = 0;
  TEST_ASSERT_EQUAL_HEX8(0x3f, machine->rdMain(0xd40a));   // DSW1: MAME defaults, upright
  TEST_ASSERT_EQUAL_HEX8(0xff, machine->rdMain(0xd40c));   // IN3: coin 3 active low, idle
}

// IN2 (d40b): b0-3 unused (1), coins active high, starts active low
static void test_in2(void) {
  boot();
  keys = 0;
  TEST_ASSERT_EQUAL_HEX8(0xcf, machine->rdMain(0xd40b));
  keys = BUTTON_COIN;
  TEST_ASSERT_EQUAL_HEX8(0xef, machine->rdMain(0xd40b));
  keys = BUTTON_START;
  TEST_ASSERT_EQUAL_HEX8(0x8f, machine->rdMain(0xd40b));
  keys = 0;
}

// 32 KB gfx all readable, no bank 1 ROM: 7000-7fff in bank 1 reads 0
static void test_rom_bounds(void) {
  boot();
  machine->gfx_ptr = 0x7fff;
  TEST_ASSERT_EQUAL_HEX8(machine->gfx_rom[0x7fff], machine->rdMain(0xd404));
  TEST_ASSERT_EQUAL_UINT16(0x8000, machine->gfx_rom_size);

  machine->selectCpu(elevator::MAIN_CPU, machine->maps[elevator::MAIN_CPU]);
  machine->wrMain(0xd50e, 0x80);
  TEST_ASSERT_EQUAL_HEX8(0x00, machine->rdZ80(0x7000));
  machine->wrMain(0xd50e, 0x00);
  TEST_ASSERT_EQUAL_HEX8(machine->main_rom[0x7000], machine->rdZ80(0x7000));
}

// coin active high and start: the game takes the credit and starts
static void test_coin_and_start(void) {
  boot();
  runTo(COIN_FRAME - 10);
  TEST_ASSERT_EQUAL_UINT8(0, memory[elevator::RAM_OFS + CREDITS]);
  runTo(COIN_FRAME + 100);
  TEST_ASSERT_EQUAL_UINT8(1, memory[elevator::RAM_OFS + CREDITS]);
  runTo(START_FRAME + 200);
  TEST_ASSERT_EQUAL_UINT8(0, memory[elevator::RAM_OFS + CREDITS]);
}
#endif

int main(int argc, char **argv) {
  UNITY_BEGIN();
#ifdef HAVE_ROM
  RUN_TEST(test_boots_to_attract);
  RUN_TEST(test_inputs_map);
  RUN_TEST(test_in2);
  RUN_TEST(test_rom_bounds);
  RUN_TEST(test_coin_and_start);
#endif
  return UNITY_END();
}
