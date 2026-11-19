#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unity.h>

// Boots the Alpine Ski ROM (alpine) on the host through the elevator
// machine class (Taito SJ board without MCU): inputs, protection latch,
// ROM bounds. ROM headers come from romconv (./convert.sh alpine); without
// them the test is skipped.
#if __has_include("../../src/machines/alpine/alpine_main_rom.h")
#define HAVE_ROM 1
#define ENABLE_ALPINE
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
#include "../../src/machines/alpine/alpine.cpp"
#undef private
#undef protected
#endif

void setUp(void) {}
void tearDown(void) {}

#ifdef HAVE_ROM
static unsigned int keys;
unsigned int Input::buttons_get(void) { return keys; }
bool Input::demoSoundsOff(void) { return false; }

static alpine *machine;

// opcode fetches at the idle loop entry per CPU
static const uint16_t IDLE_PC[2] = {0x01aa, 0x0495};
static uint32_t idleFetches[2];

// game restart after START: the reset path wipes RAM from 06a3
static const uint16_t RESET_PC = 0x06a3;
static uint32_t resetsInPlay;
static uint32_t frame;
static uint32_t coinFrame = 1000, startFrame = 1200;

extern "C" {
unsigned char OpZ80_INL(unsigned short a) {
  idleFetches[machine->current_cpu] += a == IDLE_PC[machine->current_cpu];
  resetsInPlay += machine->current_cpu == elevator::MAIN_CPU && a == RESET_PC && frame >= startFrame;
  return machine->opZ80(a);
}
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
  machine = new alpine();
  machine->init(&input, frame_buffer, sprites, memory);
  machine->reset();
  machine->start();
  machine->start();
}

// credit counter (MAME alpine: $8099 0 -> 1 on a coin, 0 after start)
static const uint16_t CREDITS = 0x0099;

static void runTo(uint32_t f) {
  while (frame < f) {
    keys = 0;
    if (frame >= coinFrame && frame < coinFrame + 5) {
      keys = BUTTON_COIN;
    }
    if (frame >= startFrame && frame < startFrame + 5) {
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
  runTo(600);
  const uint32_t tileBytes = nonZero(&memory[elevator::VRAM_OFS + 0x400], 0xc00);
  const uint32_t charBytes = nonZero(machine->charram, elevator::CHARRAM_SIZE);
  const uint32_t palBytes = nonZero(&memory[elevator::PAL_OFS], elevator::PAL_SIZE);
  printf("tilemaps %u, charram %u, palette %u\n", tileBytes, charBytes, palBytes);
  TEST_ASSERT_TRUE(machine->game_started);
  TEST_ASSERT_GREATER_THAN_UINT32(100, tileBytes);
  TEST_ASSERT_GREATER_THAN_UINT32(1000, charBytes);
  TEST_ASSERT_GREATER_THAN_UINT32(10, palBytes);
}

// MAME alpine: player 1 on IN1 (d409), IN0 is the cocktail side
static void test_inputs_map(void) {
  boot();
  static const struct { unsigned int key; uint8_t in1; } MAP[] = {
      {BUTTON_LEFT, 0xfe}, {BUTTON_RIGHT, 0xfd}, {BUTTON_FIRE, 0xef}, {BUTTON_UP, 0xff},
      {BUTTON_DOWN, 0xff}, {BUTTON_FIRE | BUTTON_UP, 0xef}};
  for (const auto &m : MAP) {
    keys = m.key;
    TEST_ASSERT_EQUAL_HEX8(m.in1, machine->rdMain(0xd409));
    TEST_ASSERT_EQUAL_HEX8(0xff, machine->rdMain(0xd408));
  }
  keys = 0;
  TEST_ASSERT_EQUAL_HEX8(0xff, machine->rdMain(0xd40a));   // DSW1: MAME defaults, upright
  TEST_ASSERT_EQUAL_HEX8(0xff, machine->rdMain(0xd40c));   // IN3: coin 3 active low, idle
}

// IN2 (d40b): coins active high, starts active low, b1-4 protection
static void test_in2_and_protection(void) {
  boot();
  machine->wrMain(0xd50f, 0x0f);   // protection value 0
  keys = 0;
  TEST_ASSERT_EQUAL_HEX8(0xc0, machine->rdMain(0xd40b));
  keys = BUTTON_COIN;
  TEST_ASSERT_EQUAL_HEX8(0xe0, machine->rdMain(0xd40b));
  keys = BUTTON_START;
  TEST_ASSERT_EQUAL_HEX8(0x80, machine->rdMain(0xd40b));
  keys = 0;

  static const struct { uint8_t written, read; } PROT[] = {
      {0x05, 0x18}, {0x07, 0x00}, {0x0c, 0x00}, {0x16, 0x08}, {0x1d, 0x18}, {0x02, 0x02}};
  for (const auto &p : PROT) {
    machine->wrMain(0xd50f, p.written);
    TEST_ASSERT_EQUAL_HEX8(0xc0 | p.read, machine->rdMain(0xd40b));
  }
}

// set 1 has no bank 1 ROM and 16 KB gfx: both read 0 beyond
static void test_rom_bounds(void) {
  boot();
  machine->gfx_ptr = 0x4000;
  TEST_ASSERT_EQUAL_HEX8(0x00, machine->rdMain(0xd404));
  machine->gfx_ptr = 0x7fff;
  TEST_ASSERT_EQUAL_HEX8(0x00, machine->rdMain(0xd404));

  machine->selectCpu(elevator::MAIN_CPU, machine->maps[elevator::MAIN_CPU]);
  machine->wrMain(0xd50e, 0x80);
  TEST_ASSERT_EQUAL_HEX8(0x00, machine->rdZ80(0x7000));
  TEST_ASSERT_EQUAL_HEX8(0x00, machine->rdZ80(0x7fff));
  machine->wrMain(0xd50e, 0x00);
  TEST_ASSERT_EQUAL_HEX8(machine->main_rom[0x7000], machine->rdZ80(0x7000));
}

// idle loops (main: wait for the vblank IRQ, sound: wait for a command)
// are skipped: a few fetches per frame, not thousands
static void test_idle_loops_skipped(void) {
  boot();
  runTo(600);
  idleFetches[0] = idleFetches[1] = 0;
  const uint32_t frames = 300;
  runTo(600 + frames);
  printf("idle fetches per frame: main %u, sound %u\n", idleFetches[0] / frames,
         idleFetches[1] / frames);
  TEST_ASSERT_LESS_THAN_UINT32(10 * frames, idleFetches[0]);
  TEST_ASSERT_LESS_THAN_UINT32(10 * frames, idleFetches[1]);
}

// coin active high and start pass the protection: the game takes the
// credit and starts
static void test_coin_and_start(void) {
  boot();
  runTo(coinFrame - 10);
  TEST_ASSERT_EQUAL_UINT8(0, memory[elevator::RAM_OFS + CREDITS]);
  runTo(coinFrame + 100);
  TEST_ASSERT_EQUAL_UINT8(1, memory[elevator::RAM_OFS + CREDITS]);
  runTo(startFrame + 500);
  TEST_ASSERT_EQUAL_UINT8(0, memory[elevator::RAM_OFS + CREDITS]);
}

// a race runs on: no restart through the reset path (MAME: the race
// still runs 700 frames after START with 2:27 on the clock). The task
// scheduler ends in EI; RET: an IRQ between them corrupted a task context.
// A fresh machine with MAME's input timing
static void test_race_runs(void) {
  boot();
  delete machine;
  Arena::reset();
  machine = new alpine();
  machine->init(&input, frame_buffer, sprites, memory);
  machine->reset();
  machine->start();
  machine->start();
  frame = 0;
  coinFrame = 599;   // MAME probe: coin in frames 600-604, start 800-804 (1-based)
  startFrame = 799;
  runTo(startFrame + 900);
  TEST_ASSERT_EQUAL_UINT32(0, resetsInPlay);
}

// a Z80 takes an IRQ only after the instruction that follows EI: EI; RET
// returns before the pending vblank IRQ is taken (Alpine's scheduler)
static void test_irq_waits_one_instruction_after_ei(void) {
  boot();
  static const uint8_t OP_EI = 0xfb, OP_RET = 0xc9;
  Z80 &z = machine->cpu[elevator::MAIN_CPU];
  const Z80 saved = z;
  memory[elevator::RAM_OFS + 0x00] = OP_EI;   // 8000
  memory[elevator::RAM_OFS + 0x01] = OP_RET;
  memory[elevator::RAM_OFS + 0x40] = 0x10;    // stack 8040: return to 8010
  memory[elevator::RAM_OFS + 0x41] = 0x80;
  z.PC.W = 0x8000;
  z.SP.W = 0x8040;
  z.IFF = 0;
  machine->main_irq = true;

  machine->stepCpu(elevator::MAIN_CPU);   // EI
  machine->stepCpu(elevator::MAIN_CPU);   // RET, IRQ still held
  TEST_ASSERT_EQUAL_HEX16(0x8010, z.PC.W);
  TEST_ASSERT_TRUE(machine->main_irq);
  machine->stepCpu(elevator::MAIN_CPU);   // IRQ taken first
  TEST_ASSERT_FALSE(machine->main_irq);
  TEST_ASSERT_EQUAL_HEX16(0x8010, memory[elevator::RAM_OFS + 0x40] | (memory[elevator::RAM_OFS + 0x41] << 8));

  z = saved;
}
#endif

int main(int argc, char **argv) {
  UNITY_BEGIN();
#ifdef HAVE_ROM
  RUN_TEST(test_boots_to_attract);
  RUN_TEST(test_inputs_map);
  RUN_TEST(test_in2_and_protection);
  RUN_TEST(test_rom_bounds);
  RUN_TEST(test_idle_loops_skipped);
  RUN_TEST(test_coin_and_start);
  RUN_TEST(test_irq_waits_one_instruction_after_ei);
  RUN_TEST(test_race_runs);
#endif
  return UNITY_END();
}
