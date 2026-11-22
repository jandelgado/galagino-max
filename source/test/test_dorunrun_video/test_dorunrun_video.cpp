#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unity.h>

// Renders MAME dorunrun RAM dumps through the docastle board's ROT0
// render_row() and compares every visible line with MAME's snapshot
// (mame_frames.h, romconv/dev/docastle --set dorunrun). ROM headers come
// from romconv (./convert.sh dorunrun): without them the test is skipped.
#if __has_include("../../src/machines/dorunrun/dorunrun_main_rom.h") && __has_include("mame_frames.h")
#define HAVE_ROM 1
#define ENABLE_DORUNRUN
#include "../../src/emulation/lzma/LzmaDec.c"
#include "../../src/emulation/arena.cpp"
#include "../../src/emulation/sn76489.cpp"
#include "../../src/cpus/z80/Z80.c"
#define Z80_TABLES_INCLUDED
#include "../../src/emulation/z80_step.cpp"
// tests publish video state and read the flip flag
#define private public
#define protected public
#include "../../src/machines/mappedZ80.cpp"
#include "../../src/machines/docastle/docastle.cpp"
#include "../../src/machines/dorunrun/dorunrun.cpp"
#undef private
#undef protected
#include "mame_frames.h"
#endif

void setUp(void) {}
void tearDown(void) {}

#ifdef HAVE_ROM
unsigned int Input::buttons_get(void) { return 0; }

static dorunrun *machine;

extern "C" {
unsigned char OpZ80_INL(unsigned short a) { return machine->opZ80(a); }
unsigned char OpPrefixZ80_INL(unsigned short a) { return machine->opZ80(a); }
unsigned char RdZ80(unsigned short a) { return machine->rdZ80(a); }
void WrZ80(unsigned short a, unsigned char v) { machine->wrZ80(a, v); }
unsigned char InZ80(unsigned short p) { return 0xff; }
void OutZ80(unsigned short p, unsigned char v) {}
void PatchZ80(Z80 *) {}
word LoopZ80(Z80 *) { return INT_NONE; }
}

static Input input;
static unsigned short frame_buffer[240 * 8];
static sprite_S sprites[128];
static unsigned char memory[RAMSIZE];
static uint16_t screen[288][240];

static const int PANEL_ROW0 = 48, PANEL_COL0 = 0, VIEW_LINES = 192, WIDTH = 240;

static uint32_t crc32(const uint8_t *p, size_t n) {
  uint32_t c = 0xffffffff;
  for (size_t i = 0; i < n; i++) {
    c ^= p[i];
    for (int k = 0; k < 8; k++) {
      c = (c >> 1) ^ (0xedb88320 & (0 - (c & 1)));
    }
  }
  return ~c;
}

static void boot(void) {
  if (machine) {
    return;
  }
  Arena::init();
  Arena::reserve(&dorunrun_arena_plan);
  machine = new dorunrun();
  machine->init(&input, frame_buffer, sprites, memory);
  machine->reset();
}

static void renderFrame(const MameFrame &m) {
  machine->vblank.publish([&m](docastle::VideoState &v) {
    memcpy(v.video, m.video, sizeof(v.video));
    memcpy(v.color, m.video + sizeof(v.video), sizeof(v.color));
    memcpy(v.sprites, m.sprites, sizeof(v.sprites));
  });
  machine->prepare_frame();
  for (int row = 0; row < 36; row++) {
    machine->render_row(row);
    memcpy(screen[row * 8], frame_buffer, sizeof(frame_buffer));
  }
}

// $TMPDIR/dorunrun_<frame>.ppm, mismatching lines marked red at the left
static void dump(const MameFrame &m, const bool *bad) {
  const char *dir = getenv("TMPDIR");
  char path[512];
  snprintf(path, sizeof(path), "%s/dorunrun_%u.ppm", dir ? dir : "/tmp", m.frame);
  FILE *f = fopen(path, "wb");
  fprintf(f, "P6\n240 288\n255\n");
  for (int y = 0; y < 288; y++) {
    for (int x = 0; x < 240; x++) {
      uint16_t v = screen[y][x];
      v = (uint16_t)((v << 8) | (v >> 8));
      uint8_t rgb[3] = {(uint8_t)((v >> 8) & 0xf8), (uint8_t)((v >> 3) & 0xfc), (uint8_t)((v << 3) & 0xf8)};
      if (x < 4 && y >= PANEL_ROW0 && y < PANEL_ROW0 + VIEW_LINES && bad[y - PANEL_ROW0]) {
        rgb[0] = 0xff, rgb[1] = rgb[2] = 0;
      }
      fwrite(rgb, 1, 3, f);
    }
  }
  fclose(f);
  printf("frame %u written to %s\n", m.frame, path);
}

static void check(int i) {
  boot();
  const MameFrame &m = mame_frames[i];
  renderFrame(m);
  bool bad[VIEW_LINES];
  int mismatches = 0;
  for (int y = 0; y < VIEW_LINES; y++) {
    const uint32_t c = crc32((const uint8_t *)&screen[PANEL_ROW0 + y][PANEL_COL0], WIDTH * 2);
    bad[y] = c != m.line_crc[y];
    mismatches += bad[y];
  }
  if (mismatches) {
    dump(m, bad);
  }
  printf("frame %u: %d of %d lines differ\n", m.frame, mismatches, VIEW_LINES);
  TEST_ASSERT_EQUAL_INT(0, mismatches);
}

static void test_frame_400(void) { check(0); }   // character parade
static void test_frame_1500(void) { check(1); }
static void test_frame_2520(void) { check(2); }  // demo play, overlapping sprites
static void test_frame_2600(void) { check(3); }
static void test_frame_2700(void) { check(4); }
static void test_frame_2800(void) { check(5); }  // overlapping sprites
static void test_frame_2900(void) { check(6); }
static void test_frame_3000(void) { check(7); }
static void test_frame_3200(void) { check(8); }
static void test_frame_3600(void) { check(9); }  // ranking

// rows outside the 240x192 view stay black
static void test_borders_black(void) {
  boot();
  renderFrame(mame_frames[4]);
  for (int y = 0; y < 288; y++) {
    for (int x = 0; x < 240; x++) {
      const bool inside = y >= PANEL_ROW0 && y < PANEL_ROW0 + VIEW_LINES && x >= PANEL_COL0 &&
                          x < PANEL_COL0 + WIDTH;
      if (!inside) {
        TEST_ASSERT_EQUAL_UINT16(0, screen[y][x]);
      }
    }
  }
}
#endif

int main(int argc, char **argv) {
  UNITY_BEGIN();
#ifdef HAVE_ROM
  RUN_TEST(test_frame_400);
  RUN_TEST(test_frame_1500);
  RUN_TEST(test_frame_2520);
  RUN_TEST(test_frame_2600);
  RUN_TEST(test_frame_2700);
  RUN_TEST(test_frame_2800);
  RUN_TEST(test_frame_2900);
  RUN_TEST(test_frame_3000);
  RUN_TEST(test_frame_3200);
  RUN_TEST(test_frame_3600);
  RUN_TEST(test_borders_black);
#endif
  return UNITY_END();
}
