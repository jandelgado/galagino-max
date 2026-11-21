#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unity.h>

// Boots Pole Position II (polepos2) on the host: the Pole Position board
// with the second ROM set and the IC25 multiplier. ROM headers come from
// romconv (./convert.sh polepos2); without them the test is skipped.
#if __has_include("../../src/machines/polepos2/polepos2_rom_sub1.h")
#define HAVE_ROM 1
#define ENABLE_POLEPOS2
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
#include "../../src/machines/polepos2/polepos2.cpp"
// last: z8000cpu.h's macros (RB, RW, SP, ...) would hit the other sources
#include "../../src/cpus/z8002/z8002.cpp"
#undef private
#undef protected
#endif

void setUp(void) {}
void tearDown(void) {}

#ifdef HAVE_ROM
static unsigned int keys;
static bool demoOff;
unsigned int Input::buttons_get(void) { return keys; }
bool Input::demoSoundsOff(void) { return demoOff; }

static polepos2 *machine;

// Z80 opcode fetches at the mailbox poll loop (call $0280 / jr $00b5)
static const uint16_t Z80_IDLE_PC = 0x00b5;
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

static const int STRIPS = 36;
static Input input;
static unsigned short frame_buffer[polepos_video::OUT_WIDTH * 8];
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
  Arena::reserve(&polepos2_arena_plan);
  machine = new polepos2();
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

static uint32_t fnv(uint32_t h, const uint8_t *p, uint32_t n) {
  for (uint32_t i = 0; i < n; i++) {
    h = (h ^ p[i]) * 16777619u;
  }
  return h;
}

static const uint8_t LATCH_SUBS = 0x30;   // RESB, RESA released

static void test_boot(void) {
  create();
  runTo(600);
  printf("alpha words %u, sub pcs %04x %04x, z80 pc %04x\n", nonZeroWords(polepos2::ALPHA_OFS, 0x800),
         machine->sub[0].pc(), machine->sub[1].pc(), machine->cpu[0].PC.W);
  TEST_ASSERT_EQUAL_UINT32(0, machine->sub[0].invalidOps());
  TEST_ASSERT_EQUAL_UINT32(0, machine->sub[1].invalidOps());
  TEST_ASSERT_EQUAL_HEX8(LATCH_SUBS, machine->latch & LATCH_SUBS);
  TEST_ASSERT_GREATER_THAN_UINT32(20, nonZeroWords(polepos2::ALPHA_OFS, 0x800));
  TEST_ASSERT_TRUE(machine->game_started);
}

static void test_two_lifetimes(void) {
  create();
  runTo(100);
  const uint32_t arena = Arena::bytesUsed();
  create();
  TEST_ASSERT_EQUAL_UINT32(arena, Arena::bytesUsed());
}

// IC25 (MAME polepos2_ic25_r): word offset < 0x100 latches the signed
// factor and returns the low byte of the last product, >= 0x100 the
// unsigned factor, the high byte, then multiplies; both bytes the same
static void test_ic25(void) {
  create();
  const uint16_t SIGNED_M3 = 0x4000 + 2 * 0xfd, UNSIGNED_200 = 0x4000 + 2 * (0x100 + 200);
  poleposBoard::subRead(machine, SIGNED_M3);
  poleposBoard::subRead(machine, UNSIGNED_200);           // -3 * 200 = -600 = 0xfda8
  TEST_ASSERT_EQUAL_HEX16(0xa8a8, poleposBoard::subRead(machine, SIGNED_M3));
  TEST_ASSERT_EQUAL_HEX16(0xfdfd, poleposBoard::subRead(machine, UNSIGNED_200));
  TEST_ASSERT_NULL(machine->pages->read[0][0x40]);        // sub1 4000-5fff: IC25
  TEST_ASSERT_NULL(machine->pages->read[0][0x5f]);
  TEST_ASSERT_NOT_NULL(machine->pages->read[0][0x60]);
  TEST_ASSERT_NOT_NULL(machine->pages->read[1][0x40]);    // sub2: ROM
}

// demo sounds: DSWA bit 1 (0 = off) on Pole Position II
static void test_demo_sounds(void) {
  demoOff = true;
  create();
  TEST_ASSERT_EQUAL_HEX8(0xfd, machine->customs.dswa);
  TEST_ASSERT_EQUAL_HEX8(0xff, machine->customs.dswb);
  demoOff = false;
  create();
  TEST_ASSERT_EQUAL_HEX8(0xff, machine->customs.dswa);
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

// the gear the game drives with: Z8002 8226, 10 low, 5 high (MAME race)
static void test_gear(void) {
  create();
  for (; frame < 2200; frame++) {
    keys = (frame >= 400 && frame < 405) ? BUTTON_EXTRA : 0;
    keys |= frame >= 500 ? BUTTON_FIRE : 0;
    machine->run_frame();
  }
  TEST_ASSERT_EQUAL_HEX16(10, ((uint16_t *)memory)[0x226 / 2]);
  machine->publishVideo();
  TEST_ASSERT_EQUAL(polepos_video::GEAR_LOW, machine->render->published.data.gear);
  keys = 0;
}

static uint32_t frameHash() {
  uint32_t h = 2166136261u;
  machine->prepare_frame();
  for (short row = 0; row < STRIPS; row++) {
    memset(frame_buffer, 0, sizeof(frame_buffer));
    machine->render_row(row);
    h = fnv(h, (const uint8_t *)frame_buffer, sizeof(frame_buffer));
  }
  return h;
}

// machine RAM and rendered screens at attract frames, recorded from this
// code after the MAME check (POLEPOS.md)
static void test_frame_hashes(void) {
  static const struct { uint32_t frame, ram, screen; } EXPECTED[] = {
      {60, 0x1551d998, 0x1d817d8f}, {600, 0x94182ec6, 0x2fdead15}, {1500, 0xafeab395, 0x4120e418},
      {2400, 0x73ea99a1, 0x9464bb35}};
  create();
  for (const auto &e : EXPECTED) {
    runTo(e.frame);
    const uint32_t ram = fnv(2166136261u, memory, polepos2::SNDRAM_OFS + 0x400);
    const uint32_t screen = frameHash();
    printf("frame %u ram 0x%08x screen 0x%08x\n", e.frame, ram, screen);
    TEST_ASSERT_EQUAL_HEX32(e.ram, ram);
    TEST_ASSERT_EQUAL_HEX32(e.screen, screen);
  }
}
#endif

int main(int, char **) {
  UNITY_BEGIN();
#ifdef HAVE_ROM
  RUN_TEST(test_boot);
  RUN_TEST(test_two_lifetimes);
  RUN_TEST(test_ic25);
  RUN_TEST(test_demo_sounds);
  RUN_TEST(test_z80_idle);
  RUN_TEST(test_gear);
  RUN_TEST(test_frame_hashes);
#endif
  return UNITY_END();
}
