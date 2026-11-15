#include <stddef.h>
#include <stdio.h>
#include <string.h>
#include <unity.h>

// Marble Madness sound board with its RAM and ROM served by the 6502
// memory map: it must do exactly what it did with its own address compare
// chain. RAM, CPU registers, YM2151 timers, POKEY registers and the output
// samples hash to the values recorded with the old handlers, after boot
// alone and with effect commands. ROM header from romconv; without it the
// test is skipped.
#if __has_include("../../src/machines/marble/marble_rom.h")
#define HAVE_ROM 1
#define ENABLE_MARBLE
#include "../../src/cpus/m6502/m6502.c"
#include "../../src/emulation/fm_common.cpp"
#include "../../src/emulation/ym2203fm.cpp"
#include "../../src/emulation/pokey.cpp"
#include "../../src/emulation/lzma/LzmaDec.c"
#include "../../src/emulation/arena.cpp"
#include "../../src/machines/marble/marble_rom.h"
#include "../../src/machines/marble/marble_opm.cpp"
#define private public
#include "../../src/machines/marble/marble_soundboard.cpp"
#undef private
#endif

void setUp(void) {}
void tearDown(void) {}

#ifdef HAVE_ROM
static MarbleSoundBoard board;
static int16_t chunk[400];  // one 60 Hz frame at 24 kHz

static uint32_t hash(uint32_t h, const void *data, size_t n) {
  const uint8_t *p = (const uint8_t *)data;
  for (size_t i = 0; i < n; i++) {
    h = (h ^ p[i]) * 16777619u;
  }
  return h;
}

// the effects the remake sends (test_marble_sound)
static const uint8_t EFFECTS[] = {0x2f, 0x30, 0x31, 0x32, 0x33, 0x37, 0x38, 0x39, 0x3c,
                                  0x3d, 0x3e, 0x42, 0x45, 0x53, 0x5e, 0x5f, 0x3a, 0x00};

// board state and every output sample after `frames` frames; play: a
// random effect every few frames
static uint32_t run(int frames, bool play) {
  static Asset<unsigned char, PLAIN> rom(marble_snd_rom_blob);
  board.reset(rom.data());
  uint32_t h = 2166136261u, seed = 5;
  for (int f = 0; f < frames; f++) {
    seed = seed * 1664525u + 1013904223u;
    if (play && f > 60 && ((seed >> 16) & 15) == 0) {
      board.command(EFFECTS[(seed >> 24) % sizeof(EFFECTS)]);
    }
    board.runFrame();
    memset(chunk, 0, sizeof(chunk));
    board.render(chunk, 400);
    h = hash(h, chunk, sizeof(chunk));
  }

  // registers up to the hooks: pc, a, x, y, sp, p
  h = hash(h, &board.cpu, offsetof(m6502_t, read));
  h = hash(h, &board.cpu.irq, 2);
  h = hash(h, board.ram, sizeof(board.ram));
  h = hash(h, board.pokey_regs, sizeof(board.pokey_regs));
  h = hash(h, board.queue, sizeof(board.queue));
  h = hash(h, board.ym_timer, sizeof(board.ym_timer));
  const uint32_t state[] = {board.latch, board.pending, board.head, board.count, board.ym_addr,
                            board.ym_control, board.ym_status, (uint32_t)board.timer_a,
                            (uint32_t)board.timer_b, (uint32_t)board.debt};
  return hash(h, state, sizeof(state));
}

static void check(int frames, bool play, uint32_t expect) {
  const uint32_t h = run(frames, play);
  printf("marble board %d frames%s: hash 0x%08x\n", frames, play ? " play" : "", h);
  TEST_ASSERT_EQUAL_HEX32(expect, h);
}

static void test_board(void) {
  check(3000, false, 0x53025fcb);
  check(6000, true, 0xb60ee222);
}
#endif

int main(int, char **) {
  UNITY_BEGIN();
#ifdef HAVE_ROM
  Arena::init();
  RUN_TEST(test_board);
#endif
  return UNITY_END();
}
