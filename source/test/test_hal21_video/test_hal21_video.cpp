#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unity.h>

// Renders MAME hal21 frames from their bg, sprite and text RAM and scroll
// registers and compares every panel line with MAME's snapshot (ROT270,
// 216 x 288, see romconv/dev/hal21/video_fixture.py). ROM headers come from
// romconv (./convert.sh hal21); without them the test is skipped.
// HAL21_PPM=<dir> writes the rendered frames that differ.
#define ENABLE_HAL21
#if __has_include("../../src/machines/hal21/hal21_rom_a.h") && __has_include("hal21_frames.h")
#define HAVE_ROM 1
#include "../../src/emulation/lzma/LzmaDec.c"
#include "../../src/emulation/arena.cpp"
#include "../../src/cpus/z80/Z80.c"
#define SNK_Z80_TABLES_INCLUDED
#include "../../src/emulation/ay8910.cpp"
#include "../../src/emulation/fm_common.cpp"
#include "../../src/emulation/ym3526fm.cpp"
#include "../../src/emulation/ym3526.cpp"
#define private public
#define protected public
#include "../../src/machines/mappedZ80.cpp"
#include "../../src/machines/snk/snk_board.cpp"
#include "../../src/machines/hal21/hal21.cpp"
#undef private
#undef protected
#include "hal21_frames.h"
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

// the panel viewport takes 224 or 240 columns: 216 game columns centered
static const int WIDTH = 216, OUT_W = 224, MARGIN = 4, HEIGHT = 288, STRIPS = HEIGHT / 8;
static const uint8_t REGS = 6;
static const uint16_t REG_ADDR[REGS] = {0xc600, 0xd300, 0xd400, 0xd500, 0xd600, 0xd700};
static Input input;
static unsigned short frame_buffer[OUT_W * 8];
static int margin_pixels; // non-black pixels left and right of the game
static unsigned short screen[HEIGHT][WIDTH];
static sprite_S sprites[128];
static unsigned char memory[RAMSIZE];
static hal21 *machine;

static uint32_t crc32(const uint8_t *p, size_t n) {
  uint32_t crc = ~0u;
  while (n--) {
    crc ^= *p++;
    for (int k = 0; k < 8; k++) crc = (crc >> 1) ^ (0xEDB88320u & (0u - (crc & 1)));
  }
  return ~crc;
}

static void boot(void) {
  if (machine) {
    return;
  }
  Arena::init();
  Arena::reserve(&hal21_arena_plan);
  machine = new hal21();
  machine->init(&input, frame_buffer, sprites, memory);
  machine->reset();
  machine->start();
  machine->start();
}

// MAME's render input into the machine, latched as at vblank
static void load(const MameFrame &m) {
  memcpy(memory + hal21::SPR_RAM, m.spr, sizeof(m.spr));
  memcpy(memory + hal21::BG_RAM, m.bg, sizeof(m.bg));
  memcpy(memory + hal21::TX_RAM, m.tx, sizeof(m.tx));
  machine->selectCpu(hal21::CPU_A, machine->maps[hal21::CPU_A]);
  for (int r = 0; r < REGS; r++) {
    machine->wrZ80(REG_ADDR[r], m.regs[r]);
  }
  machine->latchVideo();
}

static void render(void) {
  TEST_ASSERT_EQUAL_INT(OUT_W, machine->renderWidth());
  machine->prepare_frame();
  for (int s = 0; s < STRIPS; s++) {
    memset(frame_buffer, 0, OUT_W * 8 * sizeof(*frame_buffer)); // as main.cpp renderRow()
    machine->render_row(s);
    for (int l = 0; l < 8; l++) {
      const unsigned short *line = frame_buffer + OUT_W * l;
      memcpy(screen[8 * s + l], line + MARGIN, WIDTH * sizeof(*line));
      for (int x = 0; x < MARGIN; x++) {
        margin_pixels += line[x] != 0;
        margin_pixels += line[OUT_W - 1 - x] != 0;
      }
    }
  }
}

static void writePpm(int frame) {
  const char *dir = getenv("HAL21_PPM");
  if (!dir) {
    return;
  }
  char path[256];
  snprintf(path, sizeof(path), "%s/hal21_%04d.ppm", dir, frame);
  FILE *f = fopen(path, "wb");
  fprintf(f, "P6 %d %d 255\n", WIDTH, HEIGHT);
  for (int y = 0; y < HEIGHT; y++) {
    for (int x = 0; x < WIDTH; x++) {
      const uint16_t v = (uint16_t)((screen[y][x] << 8) | (screen[y][x] >> 8));
      const uint8_t rgb[3] = {(uint8_t)((v >> 11) << 3), (uint8_t)(((v >> 5) & 63) << 2),
                              (uint8_t)((v & 31) << 3)};
      fwrite(rgb, 1, 3, f);
    }
  }
  fclose(f);
}

static void test_frames_match_mame(void) {
  boot();
  int bad_frames = 0;
  for (const MameFrame &m : MAME_FRAMES) {
    load(m);
    render();
    int bad = 0;
    for (int y = 0; y < HEIGHT; y++) {
      bad += crc32((const uint8_t *)screen[y], WIDTH * 2) != m.line_crc[y];
    }
    if (bad) {
      printf("frame %d: %d of %d lines differ\n", m.frame, bad, HEIGHT);
      writePpm(m.frame);
      bad_frames++;
    }
  }
  TEST_ASSERT_EQUAL_INT(0, bad_frames);
  TEST_ASSERT_EQUAL_INT(0, margin_pixels);
}
#endif

int main(int argc, char **argv) {
  UNITY_BEGIN();
#ifdef HAVE_ROM
  RUN_TEST(test_frames_match_mame);
#endif
  return UNITY_END();
}
