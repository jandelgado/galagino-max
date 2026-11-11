#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unity.h>

// Renders MAME vangrd2 frames from their bg, fg, sprite and text RAM and
// video registers and compares every panel line with MAME's snapshot (ROT270,
// 216 x 288, see romconv/dev/vangrd2/video_fixture.py). ROM headers come from
// romconv (./convert.sh vangrd2); without them the test is skipped.
// VANGRD2_PPM=<dir> writes the rendered frames that differ.
#define ENABLE_VANGRD2
#if __has_include("../../src/machines/vangrd2/vangrd2_rom_a.h") && __has_include("vangrd2_frames.h")
#define HAVE_ROM 1
#include "../../src/emulation/lzma/LzmaDec.c"
#include "../../src/emulation/arena.cpp"
#include "../../src/cpus/z80/Z80.c"
#define SNK_Z80_TABLES_INCLUDED
#include "../../src/emulation/ay8910.cpp"
#include "../../src/emulation/snkwave.cpp"
#include "../../src/emulation/fm_common.cpp"
#include "../../src/emulation/ym3526fm.cpp"
#include "../../src/emulation/ym3526.cpp"
#define private public
#define protected public
#include "../../src/machines/mappedZ80.cpp"
#include "../../src/machines/snk/snk_board.cpp"
#include "../../src/machines/vangrd2/vangrd2.cpp"
#undef private
#undef protected
#include "vangrd2_frames.h"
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
static const uint8_t REGS = 9;
// as the game writes them: $xxF1 mirrors
static const uint16_t REG_ADDR[REGS] = {0xc8f1, 0xf8f1, 0xf9f1, 0xfaf1, 0xfbf1, 0xfcf1, 0xfdf1, 0xfef1, 0xfff1};
static Input input;
static unsigned short frame_buffer[OUT_W * 8];
static int margin_pixels; // non-black pixels left and right of the game
static unsigned short screen[HEIGHT][WIDTH];
static sprite_S sprites[128];
static unsigned char memory[RAMSIZE];
static vangrd2 *machine;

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
  Arena::reserve(&vangrd2_arena_plan);
  machine = new vangrd2();
  machine->init(&input, frame_buffer, sprites, memory);
  machine->reset();
  machine->start();
  machine->start();
}

// MAME's render input into the machine, latched as at vblank
static void load(const MameFrame &m) {
  memcpy(memory + vangrd2::SPR_RAM, m.spr, sizeof(m.spr));
  memcpy(memory + vangrd2::BG_RAM, m.bg, sizeof(m.bg));
  memcpy(memory + vangrd2::FG_RAM, m.fg, sizeof(m.fg));
  memcpy(memory + vangrd2::TX_RAM, m.tx, sizeof(m.tx));
  machine->selectCpu(vangrd2::CPU_A, machine->maps[vangrd2::CPU_A]);
  for (int r = 0; r < REGS; r++) {
    machine->wrZ80(REG_ADDR[r], m.regs[r]);
  }
  machine->latchVideo();
}

// strips of the prepared frame into screen[]
static void renderStrips(void) {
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

static void render(void) {
  TEST_ASSERT_EQUAL_INT(OUT_W, machine->renderWidth());
  machine->prepare_frame();
  renderStrips();
}

static void writePpm(int frame) {
  const char *dir = getenv("VANGRD2_PPM");
  if (!dir) {
    return;
  }
  char path[256];
  snprintf(path, sizeof(path), "%s/vangrd2_%04d.ppm", dir, frame);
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

// synthetic: a lower sprite (opaque), an opaque fg over it, an upper
// sprite of shadow pens over both: the shadow darkens the fg color, not
// the hidden sprite's
static const uint32_t SOLID[16 * 2] = {
  0x11111111, 0x11111111, 0x11111111, 0x11111111, 0x11111111, 0x11111111, 0x11111111, 0x11111111,
  0x11111111, 0x11111111, 0x11111111, 0x11111111, 0x11111111, 0x11111111, 0x11111111, 0x11111111,
  0x11111111, 0x11111111, 0x11111111, 0x11111111, 0x11111111, 0x11111111, 0x11111111, 0x11111111,
  0x11111111, 0x11111111, 0x11111111, 0x11111111, 0x11111111, 0x11111111, 0x11111111, 0x11111111};
static const uint32_t SHADE[16 * 2] = {
  0x66666666, 0x66666666, 0x66666666, 0x66666666, 0x66666666, 0x66666666, 0x66666666, 0x66666666,
  0x66666666, 0x66666666, 0x66666666, 0x66666666, 0x66666666, 0x66666666, 0x66666666, 0x66666666,
  0x66666666, 0x66666666, 0x66666666, 0x66666666, 0x66666666, 0x66666666, 0x66666666, 0x66666666,
  0x66666666, 0x66666666, 0x66666666, 0x66666666, 0x66666666, 0x66666666, 0x66666666, 0x66666666};
static const uint32_t FG_OPAQUE[256][8] = {{0x33333333, 0x33333333, 0x33333333, 0x33333333,
                                            0x33333333, 0x33333333, 0x33333333, 0x33333333}};

static void test_shadow_over_fg(void) {
  boot();
  load(MAME_FRAMES[0]);
  machine->prepare_frame();
  const uint32_t (*fg_saved)[8] = machine->fg_tiles;
  uint32_t blank_saved[sizeof(machine->blank_fg) / 4];
  memcpy(blank_saved, machine->blank_fg, sizeof(blank_saved));
  memset(machine->video.fg.map, 0, sizeof(machine->video.fg.map)); // all tile 0: pen 3
  memset(machine->blank_fg, 0, sizeof(machine->blank_fg));
  machine->fg_tiles = FG_OPAQUE;
  memset(machine->video.tx, 0xff, sizeof(machine->video.tx)); // no text over the probe

  const int sx = 100, sy = 100;
  snkBoard::SpriteDraw &under = machine->spr_list[0];
  under = {sx, sy, SOLID, 8, 16, false};
  snkBoard::SpriteDraw &over = machine->spr_list[1];
  over = {sx, sy, SHADE, 8, 16, false};
  machine->spr_count = 2;
  machine->spr_under = 1;
  renderStrips();

  // native (x, y) = (sx + 4, sy + 4): panel row 287 - x, column y - 8
  const unsigned short fg_shadow = machine->bg_shadow[0x080 - 0x080 + machine->video.fg.pal + 3];
  TEST_ASSERT_EQUAL_HEX16(fg_shadow, screen[287 - (sx + 4)][sy + 4 - 8]);

  machine->fg_tiles = fg_saved;
  memcpy(machine->blank_fg, blank_saved, sizeof(blank_saved));
}

// split 0: every sprite over fg; split 100 (> 25 sprites): every sprite
// under it. Each pixel is the split-0 one or the no-sprite one: no
// sprite lost or drawn twice
static unsigned short all_over[HEIGHT][WIDTH], no_sprites[HEIGHT][WIDTH];

static void test_split_extremes(void) {
  boot();
  const MameFrame &m = MAME_FRAMES[6];
  load(m);
  render();
  TEST_ASSERT_EQUAL_UINT8(0, machine->spr_under);
  TEST_ASSERT_GREATER_THAN_UINT8(0, machine->spr_count);
  memcpy(all_over, screen, sizeof(screen));

  machine->spr_count = 0;
  machine->spr_under = 0;
  renderStrips();
  memcpy(no_sprites, screen, sizeof(screen));

  machine->selectCpu(vangrd2::CPU_A, machine->maps[vangrd2::CPU_A]);
  machine->wrZ80(0xfaf1, 100);
  machine->latchVideo();
  render();
  TEST_ASSERT_EQUAL_UINT8(machine->spr_count, machine->spr_under);
  int hidden = 0;
  for (int y = 0; y < HEIGHT; y++) {
    for (int x = 0; x < WIDTH; x++) {
      TEST_ASSERT_TRUE(screen[y][x] == all_over[y][x] || screen[y][x] == no_sprites[y][x]);
      hidden += all_over[y][x] != no_sprites[y][x] && screen[y][x] == no_sprites[y][x];
    }
  }
  printf("split 100: %d sprite pixels under the fg\n", hidden);
  machine->wrZ80(0xfaf1, m.regs[3]);
}
#endif


int main(int argc, char **argv) {
  UNITY_BEGIN();
#ifdef HAVE_ROM
  RUN_TEST(test_frames_match_mame);
  RUN_TEST(test_shadow_over_fg);
  RUN_TEST(test_split_extremes);
#endif
  return UNITY_END();
}
