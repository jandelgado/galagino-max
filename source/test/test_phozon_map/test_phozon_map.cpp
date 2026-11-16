#include <stdio.h>
#include <string.h>
#include <unity.h>

// Phozon as recorded with its own address compare chains: RAM, CPU and
// sound registers, and the rendered frames, must keep their hashes through
// the memory map and drawing changes. ROM headers come from romconv;
// without them the tests are skipped.
#if __has_include("../../src/machines/phozon/phozon_rom_main.h")
#define HAVE_ROM 1
#define ENABLE_PHOZON
#include "../../src/emulation/lzma/LzmaDec.c"
#include "../../src/emulation/arena.cpp"
#include "../../src/emulation/blit.cpp"
#include "../../src/cpus/m6809/m6809.c"
#include "../../src/emulation/namco_wsg.cpp"
#include "../../src/machines/tileaddr.cpp"
#define private public
#define protected public
#include "../../src/machines/phozon/phozon.cpp"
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
  phozon *m = boot<phozon>();
  uint32_t h = runHash(frames, play, {PHOZON_SHARED_OFF, WSG_REGS});
  h = cpuHash(h, m->main_cpu);
  h = cpuHash(h, m->sound_cpu);
  h = cpuHash(h, m->sub_cpu);
  checkHash("phozon", frames, play, h, expect);
}

static void test_phozon(void) {
  check(6000, false, 0x54a45bb8);
  check(12000, true, 0xf82cf840);
}

static void test_frames(void) {
  boot<phozon>();
  checkFrames("phozon", machine, frame_buffer, keys, 0x7721e520);
}
#endif

int main(int, char **) {
  UNITY_BEGIN();
#ifdef HAVE_ROM
  RUN_TEST(test_phozon);
  RUN_TEST(test_frames);
#endif
  return UNITY_END();
}
