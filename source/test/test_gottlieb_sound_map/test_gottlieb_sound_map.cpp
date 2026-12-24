#include <stddef.h>
#include <stdio.h>
#include <string.h>
#include <unity.h>

// Gottlieb sound board with its ROM served by the 6502 memory map: each
// board (qbert, krull, tylz) must do exactly what it did with its own
// address compare chain. RIOT, CPU registers, DAC and the output samples
// hash to the values recorded with the old handlers, after boot alone and
// with sound commands. ROM headers come from romconv; without them the
// tests are skipped.
#if __has_include("../../src/machines/qbert/qbert_rom.h") && \
    __has_include("../../src/machines/krull/krull_rom.h") && \
    __has_include("../../src/machines/tylz/tylz_rom.h")
#define HAVE_ROM 1
#define ENABLE_QBERT
#define ENABLE_KRULL
#define ENABLE_TYLZ
#include "../../src/emulation/lzma/LzmaDec.c"
#include "../../src/emulation/arena.cpp"
#include "../../src/cpus/m6502/m6502.c"
#include "../../src/emulation/votrax.cpp"
#define private public
#include "../../src/machines/gottlieb/gottlieb_sound.cpp"
#undef private
#include "../../src/machines/qbert/qbert_rom.h"
#include "../../src/machines/krull/krull_rom.h"
#include "../../src/machines/tylz/tylz_rom.h"
#endif

void setUp(void) {}
void tearDown(void) {}

#ifdef HAVE_ROM
static uint8_t table[VotraxSc01::TABLE_BYTES] __attribute__((aligned(4)));
static GottliebSound board;

// 6502 cycles per main CPU frame (5 MHz pixel clock, 318 x 256 pixels)
static const uint32_t FRAME_CYCLES = 14570;

static uint32_t hash(uint32_t h, const void *data, size_t n) {
  const uint8_t *p = (const uint8_t *)data;
  for (size_t i = 0; i < n; i++) {
    h = (h ^ p[i]) * 16777619u;
  }
  return h;
}

// the games' configs (qbert.cpp, krull.cpp, tylz.cpp)
static void attach(const char *game) {
  static Asset<unsigned char, COMPRESSED> qrom(qbert_sound_rom_blob), qsc(qbert_sc01_blob);
  static Asset<unsigned char, COMPRESSED> krom(krull_sound_rom_blob);
  static Asset<unsigned char, COMPRESSED> trom(tylz_sound_rom_blob), tsc(tylz_sc01_blob);
  GottliebSound::Config sc = {};
  sc.table = table;
  sc.idleFlag = 0x21;
  sc.idleZero1 = 0x20;
  sc.idleZero2 = 0x23;
  sc.idlePass = 29;
  if (!strcmp(game, "krull")) {
    sc.rom = krom.data();
    sc.romBase = 0x6000;
    sc.idlePc = 0xf13b;
    sc.dacGain = 19;
  } else {
    const bool qbert = !strcmp(game, "qbert");
    sc.rom = qbert ? qrom.data() : trom.data();
    sc.sc01a = qbert ? qsc.data() : tsc.data();
    sc.romBase = 0x7000;
    sc.idlePc = 0x7035;
    sc.dacGain = 4;
  }
  board.attach(sc);
  board.reset();
}

// board state and every output sample after `frames` frames; play: a
// command pair (0xff, then a random one) every few frames, as the games send
static uint32_t run(const char *game, int frames, bool play) {
  attach(game);
  uint32_t h = 2166136261u, seed = 7;
  for (int f = 0; f < frames; f++) {
    uint8_t cmds[2];
    int n = 0;
    seed = seed * 1664525u + 1013904223u;
    if (play && f > 300 && ((seed >> 16) & 15) == 0) {
      cmds[n++] = 0xff;
      cmds[n++] = (uint8_t)(seed >> 24);
    }
    board.runFrame(cmds, n, FRAME_CYCLES);
    for (int s = board.sample(); s != GottliebSound::EMPTY; s = board.sample()) {
      const int16_t v = (int16_t)s;
      h = hash(h, &v, sizeof(v));
    }
  }

  // registers up to the hooks: pc, a, x, y, sp, p
  h = hash(h, &board.cpu, offsetof(m6502_t, read));
  h = hash(h, &board.cpu.irq, 2);
  h = hash(h, board.riot.ram, sizeof(board.riot.ram));
  const uint32_t riot[] = {board.riot.pa_out, board.riot.pa_ddr, board.riot.pb_out, board.riot.pb_ddr,
                           board.riot.timer_end, board.riot.shift, board.riot.counting,
                           board.riot.irq_timer, board.riot.ie_timer, board.riot.irq_edge,
                           board.riot.ie_edge, board.riot.pa7, board.riot.pa7_dir};
  h = hash(h, riot, sizeof(riot));
  const uint32_t state[] = {board.now, board.until - board.now, board.pa, board.dacValue, board.nmiLine,
                            board.outPhase, (uint32_t)board.area};
  return hash(h, state, sizeof(state));
}

static void check(const char *game, int frames, bool play, uint32_t expect) {
  const uint32_t h = run(game, frames, play);
  printf("%s %d frames%s: hash 0x%08x\n", game, frames, play ? " play" : "", h);
  TEST_ASSERT_EQUAL_HEX32(expect, h);
}

static void test_qbert(void) {
  check("qbert", 3000, false, 0x3b963393);
  check("qbert", 6000, true, 0xfd415d2f);
}

static void test_krull(void) {
  check("krull", 3000, false, 0x4df1f3e9);
  check("krull", 6000, true, 0x8c5d922a);
}

// the same sound ROM as qbert: the same hashes
static void test_tylz(void) {
  check("tylz", 3000, false, 0x3b963393);
  check("tylz", 6000, true, 0xfd415d2f);
}
#endif

int main(int, char **) {
  UNITY_BEGIN();
#ifdef HAVE_ROM
  Arena::init();
  RUN_TEST(test_qbert);
  RUN_TEST(test_krull);
  RUN_TEST(test_tylz);
#endif
  return UNITY_END();
}
