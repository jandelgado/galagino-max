#include <stdio.h>
#include <string.h>
#include <unity.h>

// Gaplus as recorded with its own address compare chains: RAM, CPU and
// sound registers, and the rendered frames, must keep their hashes through
// the memory map and drawing changes. ROM headers come from romconv;
// without them the tests are skipped.
#if __has_include("../../src/machines/gaplus/gaplus_rom_main.h")
#define HAVE_ROM 1
#define ENABLE_GAPLUS
#include "../../src/emulation/lzma/LzmaDec.c"
#include "../../src/emulation/arena.cpp"
#include "../../src/emulation/blit.cpp"
#include "../../src/cpus/m6809/m6809.c"
#include "../../src/emulation/namco_wsg.cpp"
#include "../../src/machines/tileaddr.cpp"
#define private public
#define protected public
#include "../../src/machines/gaplus/gaplus.cpp"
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
  gaplus *m = boot<gaplus>();
  static const uint16_t PAGE_15XX = 0x400;  // WSG registers, then RAM
  uint32_t h = runHash(frames, play, {GAPLUS_15XX_OFF, PAGE_15XX});
  h = cpuHash(h, m->main_cpu);
  h = cpuHash(h, m->sub_cpu);
  h = cpuHash(h, m->sub2_cpu);
  h = traceHash(h, memory + GAPLUS_15XX_OFF + WSG_REGS, PAGE_15XX - WSG_REGS);
  h = traceHash(h, m->customio3_ram, sizeof(m->customio3_ram));
  checkHash("gaplus", frames, play, h, expect);
}

static void test_gaplus(void) {
  check(6000, false, 0x457ad335);
  check(12000, true, 0xf1f6c4a5);
}

static void test_frames(void) {
  boot<gaplus>();
  checkFrames("gaplus", machine, frame_buffer, keys, 0xf4015641);
}
#endif

int main(int, char **) {
  UNITY_BEGIN();
#ifdef HAVE_ROM
  RUN_TEST(test_gaplus);
  RUN_TEST(test_frames);
#endif
  return UNITY_END();
}
