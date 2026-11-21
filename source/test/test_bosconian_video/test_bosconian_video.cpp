#include <stdio.h>
#include <string.h>
#include <unity.h>

// Renders MAME bosco frames from their video RAM, video registers and 05xx
// state and compares the panel with MAME's snapshot (mame_frames.h, romconv
// dev.bosconian.video_fixture): the playfield lines, the HUD band's text
// blocks and the half size radar map. ROM headers come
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

static const int WIDTH = 224, HEIGHT = 288, PF_LINES = 224, MAME_PF_COLS = 221;
static const int MAP_H = MAP_LINES / 2, MAP_W = MAP_COLS / 2;   // panel map, the machine's MAP_X / MAP_Y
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
  TEST_ASSERT_EQUAL_INT(MAME_MAP_X, MAP_X);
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
  for (int row = 0; row < HEIGHT / 8; row++) {
    memset(frame_buffer, 0, sizeof(frame_buffer));
    machine->render_row(row);
    for (int l = 0; l < 8; l++) {
      memcpy(screen[8 * row + l], frame_buffer + WIDTH * l, sizeof(screen[0]));
    }
  }
}

// the map without the radar dots: MAME's samples a dot's box leaves free
static int mapDiffs(const MameFrame &m) {
  int bad = 0;
  for (int row = MAP_Y / 8; row < (MAP_Y + MAP_H + 7) / 8; row++) {
    memset(frame_buffer, 0, sizeof(frame_buffer));
    blit::Strip s(frame_buffer, WIDTH, 8 * row);
    machine->drawMap(s);
    for (int l = 0; l < 8; l++) {
      const int my = 8 * row + l - MAP_Y;
      if (my < 0 || my >= MAP_H) {
        continue;
      }
      for (int mx = 0; mx < MAP_W; mx++) {
        if (!(m.map_mask[my] >> mx & 1) && frame_buffer[WIDTH * l + MAP_X + mx] != m.map[my][mx]) {
          bad++;
        }
      }
    }
  }
  return bad;
}

static void checkFrame(const MameFrame &m) {
  boot();
  load(m);
  render();
  int bad = 0, first = -1;
  for (int y = 0; y < HEIGHT; y++) {
    const bool pf = y < PF_LINES;
    const uint32_t crc = crc32((const uint8_t *)screen[y], 2 * (pf ? MAME_PF_COLS : MAP_X));
    if (crc != (pf ? m.line_crc[y] : m.band_crc[y - PF_LINES])) {
      bad++;
      first = first < 0 ? y : first;
    }
  }
  const int mapBad = mapDiffs(m);
  if (bad || mapBad) {
    char name[64];
    snprintf(name, sizeof(name), "render_%d.raw", m.frame);
    FILE *f = fopen(name, "wb");
    fwrite(screen, sizeof(screen), 1, f);
    fclose(f);
    char msg[160];
    snprintf(msg, sizeof(msg), "frame %d: %d lines differ, first %d, %d map pixels (dump %s)", m.frame, bad,
             first, mapBad, name);
    TEST_FAIL_MESSAGE(msg);
  }
}

#define FRAME_TEST(i) static void test_frame_##i(void) { checkFrame(MAME_FRAMES[i]); }
FRAME_TEST(0) FRAME_TEST(1) FRAME_TEST(2) FRAME_TEST(3) FRAME_TEST(4) FRAME_TEST(5) FRAME_TEST(6)
FRAME_TEST(7) FRAME_TEST(8)

// a radar dot keeps its size at half its distance from the map's corner;
// dots outside the map lines stay out of it
static void test_radar_dot(void) {
  boot();
  load(MAME_FRAMES[8]);
  memset(machine->video.dotY, 0, sizeof(machine->video.dotY));   // native line 251: below map and screen
  // shape 5 (2 x 2, pen 2) with its box at native (224 + 20, 96 + 30): attr
  // bits 1-3 = 5 ^ 7, b0 set = x below 256
  machine->video.dotAttr[4] = (2 << 1) | 1;
  machine->video.dotX[4] = 244 + 2;
  machine->video.dotY[4] = 251 - 126;
  render();
  const uint16_t c = machine->bulletColors[2];
  // shape 5's pens sit in the box's last two columns and lines (drawn flipped)
  for (int y = MAP_Y; y < MAP_Y + MAP_H; y++) {
    for (int x = MAP_X; x < MAP_X + MAP_W; x++) {
      const bool dot = x >= MAP_X + 12 && x < MAP_X + 14 && y >= MAP_Y + 17 && y < MAP_Y + 19;
      TEST_ASSERT_EQUAL_INT(dot, screen[y][x] == c);
    }
  }
}

// HUD band columns right of the map stay black
static void test_band_right_black(void) {
  boot();
  load(MAME_FRAMES[8]);
  render();
  for (int y = PF_LINES; y < HEIGHT; y++) {
    for (int x = MAP_X + MAP_W; x < WIDTH; x++) {
      TEST_ASSERT_EQUAL_HEX16(0, screen[y][x]);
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
  RUN_TEST(test_radar_dot);
  RUN_TEST(test_band_right_black);
#endif
  return UNITY_END();
}
