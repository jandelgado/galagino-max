#include <stdio.h>
#include <string.h>
#include <unity.h>

// Mappy as recorded with its own address compare chains: RAM, CPU and sound
// registers, and the rendered frames, must keep their hashes through the
// memory map and drawing changes. ROM headers come from romconv; without
// them the tests are skipped.
#if __has_include("../../src/machines/mappy/mappy_rom_main.h")
#define HAVE_ROM 1
#define ENABLE_MAPPY
#include "../../src/emulation/lzma/LzmaDec.c"
#include "../../src/emulation/arena.cpp"
#include "../../src/emulation/blit.cpp"
#include "../../src/cpus/m6809/m6809.c"
#include "../../src/emulation/namco_wsg.cpp"
#define private public
#define protected public
#include "../../src/machines/namcosuperpac/namco_superpac_board.cpp"
#include "../../src/machines/mappy/mappy.cpp"
#undef private
#undef protected
#include "../m6809_trace.h"
#include "../frame_trace.h"
#endif

void setUp(void) {}
void tearDown(void) {}

#ifdef HAVE_ROM
bool Input::demoSoundsOff(void) { return false; }

static void check(int frames, bool play, uint32_t expect) {
  mappy *m = boot<mappy>();
  uint32_t h = runHash(frames, play, {NAMCO_SUPERPAC_SHARED_OFF, WSG_REGS});
  h = cpuHash(h, m->main_cpu);
  h = cpuHash(h, m->sub_cpu);
  checkHash("mappy", frames, play, h, expect);
}

static void test_mappy(void) {
  check(6000, false, 0xc85ff719);
  check(12000, true, 0x20f94fc2);
}

static void test_frames(void) {
  boot<mappy>();
  checkFrames("mappy", machine, frame_buffer, keys, 0xc4ccb53a);
}
#endif

int main(int, char **) {
  UNITY_BEGIN();
#ifdef HAVE_ROM
  RUN_TEST(test_mappy);
  RUN_TEST(test_frames);
#endif
  return UNITY_END();
}
