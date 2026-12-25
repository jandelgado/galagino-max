#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unity.h>

// Boots the Space Cruiser ROM (spacecr) on the host through the elevator
// machine class (Taito SJ board without MCU): inputs, ROM bounds, coin
// and start. ROM headers come from romconv (./convert.sh spacecr);
// without them the test is skipped.
#if __has_include("../../src/machines/spacecr/spacecr_main_rom.h")
#define HAVE_ROM 1
#define ENABLE_SPACECR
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
#include "../../src/machines/spacecr/spacecr.cpp"
#include "../ay_state.h"
#undef private
#undef protected
#endif

void setUp(void) {}
void tearDown(void) {}

#ifdef HAVE_ROM
static unsigned int keys;
unsigned int Input::buttons_get(void) { return keys; }
bool Input::demoSoundsOff(void) { return false; }

static spacecr *machine;
static uint32_t frame;
static const uint32_t COIN_FRAME = 599, START_FRAME = 799;

// opcode fetches at the idle loop entry per CPU
static const uint16_t IDLE_PC[2] = {0x23c5, 0x03d7};
static uint32_t idleFetches[2];
static uint32_t delayFetches;   // dec a of the sound delays

extern "C" {
unsigned char OpZ80_INL(unsigned short a) {
  idleFetches[machine->current_cpu] += a == IDLE_PC[machine->current_cpu];
  delayFetches += machine->current_cpu == elevator::SOUND_CPU && (a == 0x0028 || a == 0x050b);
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

static void create(void) {
  machine = new spacecr();
  machine->init(&input, frame_buffer, sprites, memory);
  machine->reset();
  machine->start();
  machine->start();
}

static void boot(void) {
  static bool booted = false;
  if (booted) {
    return;
  }
  booted = true;
  Arena::init();
  create();
}

static uint32_t fnv(const uint8_t *p, uint32_t n, uint32_t h = 2166136261u) {
  for (uint32_t i = 0; i < n; i++) {
    h = (h ^ p[i]) * 16777619u;
  }
  return h;
}

// main + sound RAM, tilemaps, sprites, sound registers. Not the top 128
// bytes of each stack (ld sp,$87fe / ld sp,$4400) and not $8104, where the
// IRQ handler saves the main SP: an IRQ taken in the stepped loop (inside
// call $07ce) pushes 2 bytes more than one taken in a skip at $23c5.
static const uint16_t SAVED_SP = 0x0104, MAIN_STACK = 0x0780;
static const uint16_t SOUND_STACK = elevator::SND_RAM_OFS + 0x380;
static const uint16_t STACK_BYTES = 0x80;

static uint32_t stateHash(void) {
  uint32_t h = fnv(memory, SAVED_SP);
  h = fnv(memory + SAVED_SP + 2, MAIN_STACK - SAVED_SP - 2, h);
  h = fnv(memory + MAIN_STACK + STACK_BYTES, SOUND_STACK - MAIN_STACK - STACK_BYTES, h);
  h = fnv(memory + SOUND_STACK + STACK_BYTES, elevator::RAM_END - SOUND_STACK - STACK_BYTES, h);
  uint8_t soundregs[SOUNDREGS_SIZE];
  aySoundregs(machine->ay, soundregs, WITH_PORTS);
  return fnv(soundregs, sizeof(soundregs), h);
}

// credit counter ($8195 0 -> 1 on a coin, 0 after start)
static const uint16_t CREDITS = 0x0195;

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

// MAME spacecr: player 1 on IN0 (d408), 2-way, BUTTON1 b4, BUTTON2
// (continue) b5; IN1 cocktail
static void test_inputs_map(void) {
  boot();
  static const struct { unsigned int key; uint8_t in0; } MAP[] = {
      {BUTTON_LEFT, 0xfe}, {BUTTON_RIGHT, 0xfd}, {BUTTON_DOWN, 0xff}, {BUTTON_UP, 0xff},
      {BUTTON_FIRE, 0xef}, {BUTTON_START, 0xdf}, {BUTTON_B, 0xdf},
      {BUTTON_FIRE | BUTTON_LEFT, 0xee}};
  for (const auto &m : MAP) {
    keys = m.key;
    TEST_ASSERT_EQUAL_HEX8(m.in0, machine->rdMain(0xd408));
    TEST_ASSERT_EQUAL_HEX8(0xff, machine->rdMain(0xd409));
  }
  keys = 0;
  TEST_ASSERT_EQUAL_HEX8(0xff, machine->rdMain(0xd40a));   // DSW1: MAME defaults, upright
  TEST_ASSERT_EQUAL_HEX8(0xff, machine->rdMain(0xd40c));   // IN3: coin 3 active low, idle
}

// IN2 (d40b, COMMON_IN2): all active low
static void test_in2(void) {
  boot();
  keys = 0;
  TEST_ASSERT_EQUAL_HEX8(0xff, machine->rdMain(0xd40b));
  keys = BUTTON_COIN;
  TEST_ASSERT_EQUAL_HEX8(0xdf, machine->rdMain(0xd40b));
  keys = BUTTON_START;
  TEST_ASSERT_EQUAL_HEX8(0xbf, machine->rdMain(0xd40b));
  keys = 0;
}

// d48b toggles 00 / ff per read (MAME spacecr_prot_r); d40b stays IN2
static void test_protection(void) {
  boot();
  machine->selectCpu(elevator::MAIN_CPU, machine->maps[elevator::MAIN_CPU]);
  const uint8_t a = machine->rdZ80(0xd48b);
  TEST_ASSERT_EQUAL_HEX8(a ^ 0xff, machine->rdZ80(0xd48b));
  TEST_ASSERT_EQUAL_HEX8(a, machine->rdZ80(0xd48b));
  TEST_ASSERT_EQUAL_HEX8(0xff, machine->rdZ80(0xd40b));
}

// 24 KB gfx all readable; bank 1 maps cg09 at 6000 and cg10 at 7000
static void test_rom_bounds(void) {
  boot();
  machine->gfx_ptr = 0x5fff;
  TEST_ASSERT_EQUAL_HEX8(machine->gfx_rom[0x5fff], machine->rdMain(0xd404));
  TEST_ASSERT_EQUAL_UINT16(0x6000, machine->gfx_rom_size);
  TEST_ASSERT_EQUAL_UINT32(0xa000, machine->main_rom_size);

  machine->selectCpu(elevator::MAIN_CPU, machine->maps[elevator::MAIN_CPU]);
  machine->wrMain(0xd50e, 0x80);
  TEST_ASSERT_EQUAL_HEX8(machine->main_rom[0x8000], machine->rdZ80(0x6000));
  TEST_ASSERT_EQUAL_HEX8(machine->main_rom[0x9fff], machine->rdZ80(0x7fff));
  machine->wrMain(0xd50e, 0x00);
  TEST_ASSERT_EQUAL_HEX8(machine->main_rom[0x6000], machine->rdZ80(0x6000));
  TEST_ASSERT_EQUAL_HEX8(machine->main_rom[0x7fff], machine->rdZ80(0x7fff));
}

// coin and start: the game takes the credit and starts
static void test_coin_and_start(void) {
  boot();
  runTo(COIN_FRAME - 10);
  TEST_ASSERT_EQUAL_UINT8(0, memory[elevator::RAM_OFS + CREDITS]);
  runTo(COIN_FRAME + 100);
  TEST_ASSERT_EQUAL_UINT8(1, memory[elevator::RAM_OFS + CREDITS]);
  runTo(START_FRAME + 200);
  TEST_ASSERT_EQUAL_UINT8(0, memory[elevator::RAM_OFS + CREDITS]);
}
// idle loops (main: poll the task bits the vblank IRQ sets, sound: wait
// for a command) and sound delays (dec a / jr nz at $0028, $050b) are
// skipped: a few fetches per frame, not thousands. Over the attract mode,
// ROM bank 0 and 1.
static void test_idle_loops_skipped(void) {
  boot();
  delete machine;
  Arena::reset();
  create();
  const uint32_t frames = 4800;
  uint32_t bank1 = 0;
  idleFetches[0] = idleFetches[1] = delayFetches = 0;
  for (uint32_t f = 0; f < frames; f++) {
    machine->run_frame();
    machine->dac_rd = machine->dac_wr;
    bank1 += (machine->bank_ctrl & 0x80) != 0;
  }
  printf("fetches per frame: main idle %u, sound idle %u, delay %u; bank 1 in %u frames\n",
         idleFetches[0] / frames, idleFetches[1] / frames, delayFetches / frames, bank1);
  TEST_ASSERT_GREATER_THAN_UINT32(1000, bank1);
  TEST_ASSERT_LESS_THAN_UINT32(10 * frames, idleFetches[0]);
  TEST_ASSERT_LESS_THAN_UINT32(10 * frames, idleFetches[1]);
  TEST_ASSERT_LESS_THAN_UINT32(800 * frames, delayFetches);   // 2093 stepped
}

// skipping changes nothing the game sees: same state as stepping every
// loop, through attract, coin, start and 600 frames of play
static void test_idle_skip_same_state(void) {
  boot();
  delete machine;
  Arena::reset();
  create();
  frame = 0;
  runTo(START_FRAME + 600);
  const uint32_t skipped = stateHash();

  delete machine;
  Arena::reset();
  create();
  elevator::Variant &v = const_cast<elevator::Variant &>(machine->variant);
  v.mainIdlePc = v.soundIdlePc = 0;
  frame = 0;
  runTo(START_FRAME + 600);
  TEST_ASSERT_EQUAL_HEX32(stateHash(), skipped);
}
#endif

int main(int argc, char **argv) {
  UNITY_BEGIN();
#ifdef HAVE_ROM
  RUN_TEST(test_boots_to_attract);
  RUN_TEST(test_inputs_map);
  RUN_TEST(test_in2);
  RUN_TEST(test_protection);
  RUN_TEST(test_rom_bounds);
  RUN_TEST(test_coin_and_start);
  RUN_TEST(test_idle_loops_skipped);
  RUN_TEST(test_idle_skip_same_state);
#endif
  return UNITY_END();
}
