#include <stdio.h>
#include <string.h>
#include <unity.h>

// Dig Dug II and Motos (same board) as recorded with their own address
// compare chains: RAM, CPU and sound registers, and the rendered frames,
// must keep their hashes through the memory map and drawing changes. ROM
// headers come from romconv; without them the tests are skipped.
#if __has_include("../../src/machines/digdug2/digdug2_rom_main.h") && \
    __has_include("../../src/machines/motos/motos_rom_main.h")
#define HAVE_ROM 1
#define ENABLE_DIGDUG2
#define ENABLE_MOTOS
#include "../../src/emulation/lzma/LzmaDec.c"
#include "../../src/emulation/arena.cpp"
#include "../../src/emulation/blit.cpp"
#include "../../src/cpus/m6809/m6809.c"
#include "../../src/emulation/namco_wsg.cpp"
#define private public
#define protected public
#include "../../src/machines/namcosuperpac/namco_superpac_board.cpp"
#include "../../src/machines/digdug2/digdug2.cpp"
#include "../../src/machines/motos/motos.cpp"
#undef private
#undef protected
#include "../m6809_trace.h"
#include "../frame_trace.h"
#endif

void setUp(void) {}
void tearDown(void) {}

#ifdef HAVE_ROM
bool Input::demoSoundsOff(void) { return false; }

template <class M> static void check(const char *name, int frames, bool play, uint32_t expect) {
  M *m = boot<M>();
  uint32_t h = runHash(frames, play, {NAMCO_SUPERPAC_SHARED_OFF, WSG_REGS});
  h = cpuHash(h, m->main_cpu);
  h = cpuHash(h, m->sub_cpu);
  checkHash(name, frames, play, h, expect);
}

static void test_digdug2(void) {
  check<digdug2>("digdug2", 6000, false, 0x923e1d80);
  check<digdug2>("digdug2", 12000, true, 0x4290ff22);
}

static void test_motos(void) {
  check<motos>("motos", 6000, false, 0xbc90bedb);
  check<motos>("motos", 12000, true, 0x3d9880ff);
}

static void test_frames(void) {
  boot<digdug2>();
  checkFrames("digdug2", machine, frame_buffer, keys, 0xe4387214);
  boot<motos>();
  checkFrames("motos", machine, frame_buffer, keys, 0xae335312);
}
#endif

int main(int, char **) {
  UNITY_BEGIN();
#ifdef HAVE_ROM
  RUN_TEST(test_digdug2);
  RUN_TEST(test_motos);
  RUN_TEST(test_frames);
#endif
  return UNITY_END();
}
