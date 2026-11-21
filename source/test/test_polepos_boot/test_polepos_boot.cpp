#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unity.h>

// Boots Pole Position (polepos) on the host: Z80 + two Z8002, customs,
// reset lines, lifecycle. ROM headers come from romconv (./convert.sh
// polepos); without them the test is skipped.
#if __has_include("../../src/machines/polepos/polepos_rom_sub1.h")
#define HAVE_ROM 1
#define ENABLE_POLEPOS
#define Z80_TABLES_INCLUDED
#include "../../src/emulation/lzma/LzmaDec.c"
#include "../../src/emulation/arena.cpp"
#include "../../src/emulation/blit.cpp"
#include "../../src/cpus/z80/Z80.c"
#include "../../src/emulation/z80_step.cpp"
#include "../../src/cpus/mb88xx/mb88xx.cpp"
#include "../../src/emulation/namco54.cpp"
#include "../../src/machines/namco54/namco54_program.cpp"
#include "../../src/emulation/biquad.cpp"
#include "../../src/emulation/namco52.cpp"
#include "../../src/machines/polepos/polepos_sound.cpp"
#define private public
#define protected public
#include "../../src/machines/mappedZ80.cpp"
#include "../../src/emulation/namco51.cpp"
#include "../../src/machines/polepos/polepos_customs.cpp"
#include "../../src/machines/polepos/polepos_video.cpp"
#include "../../src/machines/polepos/polepos_board.cpp"
#include "../../src/machines/polepos/polepos.cpp"
// last: z8000cpu.h's macros (RB, RW, SP, ...) would hit the other sources
#include "../../src/cpus/z8002/z8002.cpp"
#undef private
#undef protected
#endif

void setUp(void) {}
void tearDown(void) {}

#ifdef HAVE_ROM
static unsigned int keys;
unsigned int Input::buttons_get(void) { return keys; }
bool Input::demoSoundsOff(void) { return false; }

static polepos *machine;

// Z80 opcode fetches at the mailbox poll loop (call $0278 / jr $00b1)
static const uint16_t Z80_IDLE_PC = 0x00b1;
static uint32_t idleFetches;

extern "C" {
unsigned char OpZ80_INL(unsigned short a) {
  idleFetches += a == Z80_IDLE_PC;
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
static unsigned short frame_buffer[256 * 8];
static sprite_S sprites[128];
alignas(4) static unsigned char memory[RAMSIZE];
static uint32_t frame;

// a fresh machine as main.cpp's switchTo() + emulation_start() build it
static void create(void) {
  static bool arenaUp = false;
  if (!arenaUp) {
    Arena::init();
    arenaUp = true;
  }
  delete machine;
  Arena::reserve(&polepos_arena_plan);
  machine = new polepos();
  machine->init(&input, frame_buffer, sprites, memory);
  machine->reset();
  machine->start();
  machine->start();
  frame = 0;
}

static void runTo(uint32_t f) {
  for (; frame < f; frame++) {
    machine->run_frame();
  }
}

static uint32_t nonZeroWords(uint16_t ofs, uint16_t bytes) {
  const uint16_t *w = (const uint16_t *)(memory + ofs);
  uint32_t c = 0;
  for (uint16_t i = 0; i < bytes / 2; i++) {
    c += w[i] != 0;
  }
  return c;
}

static const uint8_t LATCH_SUBS = 0x30;   // RESB, RESA released

static void assertBooted(void) {
  TEST_ASSERT_EQUAL_UINT32(0, machine->sub[0].invalidOps());
  TEST_ASSERT_EQUAL_UINT32(0, machine->sub[1].invalidOps());
  TEST_ASSERT_EQUAL_HEX8(LATCH_SUBS, machine->latch & LATCH_SUBS);
  TEST_ASSERT_GREATER_THAN_UINT32(20, nonZeroWords(polepos::ALPHA_OFS, 0x800));
  TEST_ASSERT_TRUE(machine->game_started);
}

static void test_boot(void) {
  create();
  runTo(600);
  printf("alpha words %u, sub pcs %04x %04x, z80 pc %04x\n", nonZeroWords(polepos::ALPHA_OFS, 0x800),
         machine->sub[0].pc(), machine->sub[1].pc(), machine->cpu[0].PC.W);
  assertBooted();
}

// latch bit 4 holds sub1 in reset; released, it starts at its reset vector
static void test_reset_lines(void) {
  create();
  runTo(600);
  machine->ioWrite(0xa004, 0);
  const uint16_t held = machine->sub[0].pc();
  runTo(601);
  TEST_ASSERT_EQUAL_HEX16(held, machine->sub[0].pc());

  machine->ioWrite(0xa004, 1);
  const uint16_t resetPc = machine->subRom[0][2];
  machine->runSub(0, 1);
  TEST_ASSERT_TRUE(machine->sub[0].pc() >= resetPc && machine->sub[0].pc() <= resetPc + 6);
}

static void test_reset_in_race(void) {
  create();
  runTo(300);
  const uint32_t arena = Arena::bytesUsed();
  machine->reset();
  machine->start();
  machine->start();
  TEST_ASSERT_EQUAL_UINT32(arena, Arena::bytesUsed());
  frame = 0;
  runTo(600);
  assertBooted();
}

static void test_two_lifetimes(void) {
  create();
  runTo(100);
  const uint32_t arena = Arena::bytesUsed();
  create();
  TEST_ASSERT_EQUAL_UINT32(arena, Arena::bytesUsed());
  runTo(600);
  assertBooted();
}

// the mailbox poll is skipped: a few passes per frame instead of ~700
static void test_z80_idle(void) {
  create();
  runTo(600);
  idleFetches = 0;
  runTo(660);
  printf("z80 idle fetches per frame: %u\n", idleFetches / 60);
  TEST_ASSERT_LESS_THAN_UINT32(10, idleFetches / 60);
}

static uint32_t fnv(const uint8_t *p, uint32_t n) {
  uint32_t h = 2166136261u;
  for (uint32_t i = 0; i < n; i++) {
    h = (h ^ p[i]) * 16777619u;
  }
  return h;
}

// machine RAM at fixed attract frames, recorded from this code
static void test_frame_hashes(void) {
  static const struct { uint32_t frame, hash; } EXPECTED[] = {
      {60, 0x1551d998}, {300, 0x2680d1eb}, {600, 0x2323e0c9}, {1200, 0xf1669e29}};
  create();
  for (const auto &e : EXPECTED) {
    runTo(e.frame);
    const uint32_t h = fnv(memory, polepos::SNDRAM_OFS + 0x400);
    printf("frame %u hash 0x%08x\n", e.frame, h);
    TEST_ASSERT_EQUAL_HEX32(e.hash, h);
  }
}
#endif

int main(int, char **) {
  UNITY_BEGIN();
#ifdef HAVE_ROM
  RUN_TEST(test_boot);
  RUN_TEST(test_reset_lines);
  RUN_TEST(test_reset_in_race);
  RUN_TEST(test_two_lifetimes);
  RUN_TEST(test_frame_hashes);
  RUN_TEST(test_z80_idle);
#endif
  return UNITY_END();
}
