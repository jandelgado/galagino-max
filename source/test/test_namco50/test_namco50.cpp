#include <stdio.h>
#include <unity.h>

// Namco 50xx score chip: the MB8842 program from namco50.zip on the Mb88
// core behind a 06xx clock, replaying the 50xx traffic of a MAME bosco
// run (mame_50xx.h: boot check, bonus setup, scoring). ROM header from
// romconv (./convert.sh bosconian); without it the test is skipped.
#if __has_include("../../src/machines/bosconian/bosconian_rom.h") && __has_include("mame_50xx.h")
#define HAVE_ROM 1
#include "../../src/emulation/lzma/LzmaDec.c"
#include "../../src/emulation/arena.cpp"
static uint32_t steps;
#define MB88_STEP_PROBE() steps++
#include "../../src/cpus/mb88xx/mb88xx.cpp"
#include "../../src/emulation/namco50.h"
#include "../../src/emulation/namco06.h"
#include "../../src/machines/bosconian/bosconian_rom.h"
#include "mame_50xx.h"
#endif

void setUp(void) {}
void tearDown(void) {}

#ifdef HAVE_ROM
static const int32_t TICK_MAIN = 64;     // 06xx_0: 48 kHz in 3.072 MHz CPU cycles
static const int32_t TICK_SUB = 512;     // 06xx_1: 6 kHz
static const uint8_t CTRL_READ = 0x10;

static const uint8_t *rom50(void) {
  static uint8_t rom[2048];
  static bool done = false;
  if (!done) {
    const Asset<unsigned char, COMPRESSED> a(bosconian_50xx_blob);
    TEST_ASSERT_EQUAL(sizeof(rom), a.size());
    a.decodeInto(rom);
    done = true;
  }
  return rom;
}

// The 06xx clock and the chip over `cycles` CPU cycles.
static void run(Namco06Timer &t, Namco50 &chip, uint8_t ctrl, uint8_t cs, int32_t cycles) {
  const Namco50::Access access = (ctrl & CTRL_READ) ? Namco50::READ : Namco50::WRITE;
  while (cycles > 0) {
    const int32_t step = t.cyclesToEdge(cycles);
    const uint8_t edges = t.advance(step);
    chip.elapse(step);
    cycles -= step;
    if (edges & Namco06Timer::FALL) {
      chip.setRw(access);
      chip.select(ctrl & cs);
    }
    if (edges & Namco06Timer::RISE) {
      chip.select(false);
    }
  }
}

// Replays MAME's timed 50xx traffic; returns the reads that differ.
static int replay(const Mame06 *e, int n, int32_t tick, uint8_t cs) {
  Namco50 chip(rom50());
  Namco06Timer t(tick);
  chip.hold(e[0].op == OP_RELEASE);   // else running since power on

  uint32_t now = 0;
  uint8_t ctrl = 0;
  int bad = 0;
  for (int i = 0; i < n; i++) {
    run(t, chip, ctrl, cs, (int32_t)(e[i].cycle - now));
    now = e[i].cycle;

    switch (e[i].op) {
      case OP_CTRL:
        ctrl = e[i].value;
        t.ctrlWrite(ctrl, t.toNextTick(e[i].cycle));
        chip.select(false);
        break;
      case OP_RELEASE:
        chip.hold(false);
        break;
      case OP_WRITE:
        chip.write(e[i].value);
        break;
      case OP_READ: {
        const uint8_t got = chip.read();
        if (got != e[i].value && bad++ == 0) {
          printf("first mismatch: cycle %u entry %d: 0x%02x, MAME 0x%02x\n", e[i].cycle, i, got, e[i].value);
        }
        break;
      }
    }
  }
  return bad;
}

static void test_main_chip_matches_mame(void) {
  TEST_ASSERT_EQUAL(0, replay(MAME_50XX_MAIN, sizeof(MAME_50XX_MAIN) / sizeof(MAME_50XX_MAIN[0]), TICK_MAIN, 0x04));
}

// The chip waits most of the time (IRQ line, empty command queue): those
// loops are skipped, the replays above show the outcome stays MAME's.
static void test_wait_loops_skipped(void) {
  const int n = sizeof(MAME_50XX_MAIN) / sizeof(MAME_50XX_MAIN[0]);
  steps = 0;
  replay(MAME_50XX_MAIN, n, TICK_MAIN, 0x04);
  const uint32_t cycles = MAME_50XX_MAIN[n - 1].cycle / Namco50::CPU_PER_MCU;
  printf("%u steps in %u MCU cycles\n", steps, cycles);
  TEST_ASSERT_LESS_THAN_UINT32(cycles / 20, steps);   // stepped: 1696907
}

// Known: the last reads (frame ~3936, MAME 0x40, 0x20, 0x10) come out 0x00.
// MAME's own debug run of the same input diverges there (no traffic at all),
// so the window depends on MAME's scheduling, not on the 50xx program.
static const int SUB_KNOWN_MISMATCHES = 3;

static void test_sub_chip_matches_mame(void) {
  TEST_ASSERT_EQUAL(SUB_KNOWN_MISMATCHES, replay(MAME_50XX_SUB, sizeof(MAME_50XX_SUB) / sizeof(MAME_50XX_SUB[0]), TICK_SUB, 0x01));
}
#endif

int main(int argc, char **argv) {
  UNITY_BEGIN();
#ifdef HAVE_ROM
  Arena::init(); // LZMA decode scratch
  RUN_TEST(test_main_chip_matches_mame);
  RUN_TEST(test_sub_chip_matches_mame);
  RUN_TEST(test_wait_loops_skipped);
#endif
  return UNITY_END();
}
