#include <stdio.h>
#include <string.h>
#include <unity.h>

// Renders MAME gunsmoke frames from their video RAM and compares every panel
// line with MAME's snapshot. ROM headers come from romconv (./convert.sh
// gunsmoke); without them the tests are skipped. The machine's video latch
// and render state are private: this test opens them up.
#if __has_include("../../src/machines/gunsmoke/gunsmoke_rom.h") && __has_include("mame_frames.h")
#define HAVE_ROM 1
#define ENABLE_GUNSMOKE
#include "../../src/emulation/lzma/LzmaDec.c"
#include "../../src/emulation/arena.cpp"
#include "../../src/emulation/blit.cpp"
#include "../../src/cpus/z80/Z80.c"
#include "../../src/emulation/fm_common.cpp"
#include "../../src/emulation/ym2203fm.cpp"
#include "../../src/emulation/ay8910.cpp"
#include "../../src/emulation/ym2203.cpp"
#define private public
#define protected public
#include "../../src/machines/mappedZ80.cpp"
#include "../../src/machines/gunsmoke/gunsmoke.cpp"
#undef private
#undef protected
#include "mame_frames.h"
#endif

void setUp(void) {}
void tearDown(void) {}

#ifdef HAVE_ROM
unsigned int Input::buttons_get(void) { return 0; }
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

static const int WIDTH = 224, HEIGHT = 256, FIRST_ROW = 2;
static Input input;
static unsigned short frame_buffer[WIDTH * 8];
static unsigned short screen[HEIGHT][WIDTH];
static sprite_S sprites[128];
static unsigned char memory[RAMSIZE];
static gunsmoke *machine;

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
  Arena::reserve(&gunsmoke_arena_plan);
  machine = new gunsmoke();
  machine->init(&input, frame_buffer, sprites, memory);
  machine->reset();
}

// main CPU writes as the game did, then the vblank latch and the render
static void load(const uint8_t *fg, const uint8_t *scroll, const uint8_t (*spr)[4], uint8_t c804,
                 uint8_t d806) {
  memcpy(memory + gunsmoke::FG_CODE, fg, 0x800);
  for (int s = 0; s < 128; s++) {
    memcpy(memory + gunsmoke::SPRITE_RAM + 32 * s, spr[s], 4);
  }
  for (int i = 0; i < 3; i++) {
    machine->wrZ80(0xd800 + i, scroll[i]);
  }
  machine->wrZ80(0xc804, c804);
  machine->wrZ80(0xd806, d806);
  machine->latchVideo();
  machine->prepare_frame();
}

static void render(void) {
  for (int row = FIRST_ROW; row < FIRST_ROW + HEIGHT / 8; row++) {
    memset(frame_buffer, 0, sizeof(frame_buffer));
    machine->render_row(row);
    memcpy(screen[8 * (row - FIRST_ROW)], frame_buffer, sizeof(frame_buffer));
  }
}

static void checkFrame(const MameFrame &m) {
  boot();
  load(m.fg, m.scroll, m.sprites, m.c804, m.d806);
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
    char msg[96];
    snprintf(msg, sizeof(msg), "frame %d: %d lines differ, first %d (dump %s)", m.frame, bad, first, name);
    TEST_FAIL_MESSAGE(msg);
  }
}

#define FRAME_TEST(i) static void test_frame_##i(void) { checkFrame(MAME_FRAMES[i]); }
FRAME_TEST(0) FRAME_TEST(1) FRAME_TEST(2) FRAME_TEST(3) FRAME_TEST(4) FRAME_TEST(5) FRAME_TEST(6)
FRAME_TEST(7) FRAME_TEST(8) FRAME_TEST(9) FRAME_TEST(10) FRAME_TEST(11) FRAME_TEST(12)

// first sprite code with pixels in both native halves
static int findCode(void) {
  for (int c = 1; c < 2048; c++) {
    uint32_t lo = 0, hi = 0;
    for (int l = 0; l < 8; l++) {
      lo |= machine->sprite_gfx[c][2 * l] | machine->sprite_gfx[c][2 * l + 1];
      hi |= machine->sprite_gfx[c][2 * (l + 8)] | machine->sprite_gfx[c][2 * (l + 8) + 1];
    }
    if (lo && hi) {
      return c;
    }
  }
  return -1;
}

static void hideSprites(uint8_t (*spr)[4]) {
  memset(spr, 0, 128 * 4);
  for (int s = 0; s < 128; s++) {
    spr[s][2] = 0xf0; // vy 224: below the visible area
  }
}

// sx bit 8 (attr b5) set: sx = 0xF8 - 256 = -8, only native x 0..7 of
// the sprite shows, at the bottom panel lines; nothing else is drawn
static void test_negative_sx_sprite(void) {
  boot();
  static const uint8_t fg[0x800] = {};
  static const uint8_t scroll[3] = {};
  static uint8_t spr[128][4];
  hideSprites(spr);
  const int code = findCode();
  TEST_ASSERT_TRUE(code > 0 && code < 256);
  spr[0][0] = code;
  spr[0][1] = 0x20;
  spr[0][2] = 100 + 16; // vy 100
  spr[0][3] = 0xf8;
  load(fg, scroll, spr, 0x00, D806_SPRITES);
  render();

  int inside = 0, outside = 0;
  for (int y = 0; y < HEIGHT; y++) {
    for (int x = 0; x < WIDTH; x++) {
      if (!screen[y][x]) {
        continue;
      }
      const bool in_box = y >= HEIGHT - 8 && x >= 100 && x < 116;
      inside += in_box;
      outside += !in_box;
    }
  }
  TEST_ASSERT_GREATER_THAN_INT(0, inside);
  TEST_ASSERT_EQUAL_INT(0, outside);
}

// bank 3 + d806 offset 7 = bank 10: code 2560 + n wraps to 512 + n (2048 sprites)
static void test_sprite_code_wraps(void) {
  boot();
  static const uint8_t fg[0x800] = {};
  static const uint8_t scroll[3] = {};
  static uint8_t spr[128][4];
  hideSprites(spr);
  const int n = 5;
  spr[0][0] = n;
  spr[0][2] = 100 + 16;
  spr[0][3] = 100;
  spr[0][1] = 0xc0; // bank 3
  load(fg, scroll, spr, 0x00, D806_SPRITES | 7);
  render();
  static unsigned short wrapped[HEIGHT][WIDTH];
  memcpy(wrapped, screen, sizeof(screen));
  int drawn = 0;
  for (int y = 0; y < HEIGHT; y++) {
    for (int x = 0; x < WIDTH; x++) {
      drawn += screen[y][x] != 0;
    }
  }
  TEST_ASSERT_GREATER_THAN_INT(0, drawn);

  spr[0][1] = 0x80; // bank 2: code 512 + n
  load(fg, scroll, spr, 0x00, D806_SPRITES);
  render();
  TEST_ASSERT_EQUAL_MEMORY(screen, wrapped, sizeof(screen));
}

// the bg map has 2048 columns of 32 px: one column of scroll shifts the picture by one panel
// line and the last map column is followed by the first
static void test_scroll_wraps(void) {
  boot();
  static const uint8_t fg[0x800] = {};
  static uint8_t spr[128][4];
  hideSprites(spr);
  static const uint8_t at0[3] = {0x00, 0x00, 0x00};
  static const uint8_t at_ffff[3] = {0xff, 0xff, 0x00};
  load(fg, at0, spr, 0x00, D806_BG);
  render();
  static unsigned short zero[HEIGHT][WIDTH];
  memcpy(zero, screen, sizeof(screen));
  load(fg, at_ffff, spr, 0x00, D806_BG);
  render();

  int drawn = 0;
  for (int y = 0; y < HEIGHT - 1; y++) {
    TEST_ASSERT_EQUAL_MEMORY(zero[y + 1], screen[y], sizeof(screen[y]));
    drawn += screen[y][WIDTH / 2] != 0;
  }
  TEST_ASSERT_GREATER_THAN_INT(100, drawn);
}
#endif

int main(int argc, char **argv) {
  UNITY_BEGIN();
#ifdef HAVE_ROM
  RUN_TEST(test_negative_sx_sprite);
  RUN_TEST(test_sprite_code_wraps);
  RUN_TEST(test_scroll_wraps);
  RUN_TEST(test_frame_0);
  RUN_TEST(test_frame_1);
  RUN_TEST(test_frame_2);
  RUN_TEST(test_frame_3);
  RUN_TEST(test_frame_4);
  RUN_TEST(test_frame_5);
  RUN_TEST(test_frame_6);
  RUN_TEST(test_frame_7);
  RUN_TEST(test_frame_8);
  RUN_TEST(test_frame_9);
  RUN_TEST(test_frame_10);
  RUN_TEST(test_frame_11);
  RUN_TEST(test_frame_12);
#endif
  return UNITY_END();
}
