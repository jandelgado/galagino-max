#include <stdio.h>
#include <string.h>
#include <unity.h>

// Renders MAME bosco frames from their video RAM, video registers and 05xx
// state and compares every panel line of the crop with MAME's snapshot
// (mame_frames.h, romconv dev.bosconian.video_fixture). ROM headers come
// from romconv (./convert.sh bosconian); without them the tests are
// skipped. The machine's video latch is private: this test opens it up.
#if __has_include("../../src/machines/bosconian/bosconian_rom.h") && __has_include("mame_frames.h")
#define HAVE_ROM 1
#define ENABLE_BOSCONIAN
#define Z80_TABLES_INCLUDED
#include "../../src/emulation/lzma/LzmaDec.c"
#include "../../src/emulation/arena.cpp"
#include "../../src/emulation/blit.cpp"
#include "../../src/cpus/z80/Z80.c"
#include "../../src/emulation/z80_step.cpp"
#include "../../src/cpus/mb88xx/mb88xx.cpp"
#include "../../src/emulation/namco51.cpp"
#include "../../src/emulation/biquad.cpp"
#include "../../src/emulation/namco52.cpp"
#include "../../src/emulation/namco54.cpp"
#include "../../src/emulation/namco_wsg.cpp"
#include "../../src/machines/namco54/namco54_program.cpp"
#define private public
#define protected public
#include "../../src/machines/mappedZ80.cpp"
#include "../../src/machines/bosconian/bosconian.cpp"
#undef private
#undef protected
#include "mame_frames.h"
#endif

void setUp(void) {}
void tearDown(void) {}

#ifdef HAVE_ROM
unsigned int Input::buttons_get(void) { return 0; }
bool Input::demoSoundsOff(void) { return false; }
extern "C" {
unsigned char OpZ80_INL(unsigned short) { return 0; }
unsigned char OpPrefixZ80_INL(unsigned short) { return 0; }
unsigned char RdZ80(unsigned short) { return 0; }
void WrZ80(unsigned short, unsigned char) {}
unsigned char InZ80(unsigned short) { return 0xff; }
void OutZ80(unsigned short, unsigned char) {}
void PatchZ80(Z80 *) {}
word LoopZ80(Z80 *) { return INT_NONE; }
}

static const int WIDTH = 240, HEIGHT = 224, FIRST_ROW = 4;
static Input input;
static unsigned short frame_buffer[256 * 8];
static unsigned short screen[HEIGHT][WIDTH];
static sprite_S sprites[128];
static unsigned char memory[RAMSIZE];
static bosconian *machine;

static uint32_t crc32(const uint8_t *p, size_t n) {
  uint32_t crc = ~0u;
  while (n--) {
    crc ^= *p++;
    for (int k = 0; k < 8; k++) {
      crc = (crc >> 1) ^ (0xEDB88320u & (0u - (crc & 1)));
    }
  }
  return ~crc;
}

static void boot(void) {
  if (machine) {
    return;
  }
  Arena::init();
  Arena::reserve(&bosconian_arena_plan);
  machine = new bosconian();
  machine->init(&input, frame_buffer, sprites, memory);
  machine->reset();
  machine->start();
  TEST_ASSERT_EQUAL_INT(WIDTH, machine->renderWidth());
  TEST_ASSERT_EQUAL_INT(MAME_PF_LEFT, bosconian::PF_LEFT);
}

// the CPUs' writes as the game made them, then the vblank latch
static void load(const MameFrame &m) {
  memcpy(memory + bosconian::VRAM_OFS, m.vram, sizeof(m.vram));
  for (uint16_t a = 0; a < sizeof(m.regs); a++) {
    machine->wrZ80(0x9800 + a, m.regs[a]);
  }
  machine->starsOn = m.starsOn;
  machine->starSet[0] = m.setA;
  machine->starSet[1] = m.setB;
  machine->starVisible = m.starVisible;
  machine->publishVideo();
  machine->prepare_frame();
}

static void render(void) {
  for (int row = FIRST_ROW; row < FIRST_ROW + HEIGHT / 8; row++) {
    memset(frame_buffer, 0, sizeof(frame_buffer));
    machine->render_row(row);
    for (int l = 0; l < 8; l++) {
      memcpy(screen[8 * (row - FIRST_ROW) + l], frame_buffer + WIDTH * l, sizeof(screen[0]));
    }
  }
}

static void checkFrame(const MameFrame &m) {
  boot();
  load(m);
  render();
  int bad = 0, first = -1;
  for (int y = 0; y < HEIGHT; y++) {
    if (crc32((const uint8_t *)screen[y], sizeof(screen[y])) != m.line_crc[y]) {
      bad++;
      first = first < 0 ? y : first;
    }
  }
  if (bad) {
    char name[64];
    snprintf(name, sizeof(name), "render_%d.raw", m.frame);
    FILE *f = fopen(name, "wb");
    fwrite(screen, sizeof(screen), 1, f);
    fclose(f);
    char msg[160];
    snprintf(msg, sizeof(msg), "frame %d: %d lines differ, first %d (dump %s)", m.frame, bad, first, name);
    TEST_FAIL_MESSAGE(msg);
  }
}

#define FRAME_TEST(i) static void test_frame_##i(void) { checkFrame(MAME_FRAMES[i]); }
FRAME_TEST(0) FRAME_TEST(1) FRAME_TEST(2) FRAME_TEST(3) FRAME_TEST(4) FRAME_TEST(5) FRAME_TEST(6)
FRAME_TEST(7) FRAME_TEST(8)

// panel rows outside the 224 game lines stay black
static void test_border_rows_black(void) {
  boot();
  load(MAME_FRAMES[8]);
  for (int row = 0; row < 36; row++) {
    if (row >= FIRST_ROW && row < FIRST_ROW + HEIGHT / 8) {
      continue;
    }
    memset(frame_buffer, 0xff, sizeof(frame_buffer));
    machine->render_row(row);
    for (int i = 0; i < WIDTH * 8; i++) {
      TEST_ASSERT_EQUAL_HEX16(0, frame_buffer[i]);
    }
  }
}
#endif

int main(int, char **) {
  UNITY_BEGIN();
#ifdef HAVE_ROM
  RUN_TEST(test_frame_0);
  RUN_TEST(test_frame_1);
  RUN_TEST(test_frame_2);
  RUN_TEST(test_frame_3);
  RUN_TEST(test_frame_4);
  RUN_TEST(test_frame_5);
  RUN_TEST(test_frame_6);
  RUN_TEST(test_frame_7);
  RUN_TEST(test_frame_8);
  RUN_TEST(test_border_rows_black);
#endif
  return UNITY_END();
}
