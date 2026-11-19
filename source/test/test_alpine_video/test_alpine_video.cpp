#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unity.h>

// Alpine Ski video (ROT270): render against MAME reference frames. ROM
// headers come from romconv (./convert.sh alpine); without them the test
// is skipped.
#if __has_include("../../src/machines/alpine/alpine_main_rom.h") && __has_include("mame_frames.h")
#define HAVE_ROM 1
#define ENABLE_ALPINE
#define Z80_TABLES_INCLUDED
#include "mame_frames.h"
#include "../../src/emulation/lzma/LzmaDec.c"
#include "../../src/emulation/arena.cpp"
#include "../../src/cpus/z80/Z80.c"
#include "../../src/emulation/z80_step.cpp"
#include "../../src/emulation/ay8910.cpp"
#define private public
#define protected public
#include "../../src/machines/mappedZ80.cpp"
#include "../../src/machines/elevator/elevator.cpp"
#include "../../src/machines/alpine/alpine.cpp"
#undef private
#undef protected
#endif

void setUp(void) {}
void tearDown(void) {}

#ifdef HAVE_ROM
static unsigned int keys;
unsigned int Input::buttons_get(void) { return keys; }
bool Input::demoSoundsOff(void) { return false; }

static alpine *machine = nullptr;

extern "C" {
unsigned char OpZ80_INL(unsigned short a) { return machine->opZ80(a); }
unsigned char OpPrefixZ80_INL(unsigned short a) { return machine->opZ80(a); }
unsigned char RdZ80(unsigned short a) { return machine->rdZ80(a); }
void WrZ80(unsigned short a, unsigned char v) { machine->wrZ80(a, v); }
unsigned char InZ80(unsigned short p) { return machine->inZ80(p); }
void OutZ80(unsigned short p, unsigned char v) { machine->outZ80(p, v); }
void PatchZ80(Z80 *) {}
word LoopZ80(Z80 *) { return INT_NONE; }
}

static const int W = 224;
static Input input;
static unsigned short frame_buffer[240 * 8];
static sprite_S sprites[128];
static unsigned char memory[RAMSIZE];
static uint16_t screen[288][W];

static const int PANEL_LINE0 = 8 * 2;   // strip 2 = native x 255
static const uint16_t RED = 0x00f8;     // RGB565 swapped

static void create(void) {
  if (machine) {
    return;
  }
  Arena::init();
  machine = new alpine();
  machine->init(&input, frame_buffer, sprites, memory);
  machine->reset();
}

// MAME state blob (mame_fixture.lua order) -> published VideoState
static void publish(const uint8_t *st) {
  machine->vblank.publish([st](elevator::VideoState &v) {
    const uint8_t *p = st;
    memcpy(v.tilemap, p, sizeof(v.tilemap)); p += sizeof(v.tilemap);
    memcpy(v.colscroll, p, sizeof(v.colscroll)); p += sizeof(v.colscroll);
    memcpy(v.spr, p, sizeof(v.spr)); p += sizeof(v.spr);
    memcpy(v.pal, p, sizeof(v.pal)); p += sizeof(v.pal);
    memcpy(v.scroll, p, sizeof(v.scroll)); p += sizeof(v.scroll);
    memcpy(v.colorbank, p, sizeof(v.colorbank)); p += sizeof(v.colorbank);
    v.mode = *p++;
    v.prio = *p;
  });
}

static void renderScreen(void) {
  TEST_ASSERT_EQUAL_INT(W, machine->renderWidth());
  machine->prepare_frame();
  for (int row = 0; row < 36; row++) {
    memset(frame_buffer, 0, sizeof(frame_buffer));
    machine->render_row(row);
    memcpy(screen[row * 8], frame_buffer, sizeof(screen[0]) * 8);
  }
}

static uint32_t crc32(const uint8_t *p, size_t n) {
  uint32_t c = 0xffffffffu;
  for (size_t i = 0; i < n; i++) {
    c ^= p[i];
    for (int k = 0; k < 8; k++) {
      c = (c >> 1) ^ (0xedb88320u & (0u - (c & 1)));
    }
  }
  return ~c;
}

static void writePpm(const char *name) {
  const char *dir = getenv("TMPDIR");
  char path[512];
  snprintf(path, sizeof(path), "%s/%s.ppm", dir ? dir : "/tmp", name);
  FILE *f = fopen(path, "wb");
  if (!f) {
    return;
  }
  fprintf(f, "P6\n%d 288\n255\n", W);
  for (int y = 0; y < 288; y++) {
    for (int x = 0; x < W; x++) {
      const uint16_t v = (uint16_t)((screen[y][x] << 8) | (screen[y][x] >> 8));
      const uint8_t rgb[3] = {(uint8_t)((v >> 8) & 0xf8), (uint8_t)((v >> 3) & 0xfc), (uint8_t)((v << 3) & 0xf8)};
      fwrite(rgb, 1, 3, f);
    }
  }
  fclose(f);
  printf("wrote %s\n", path);
}

// every line of 6 attract frames (title, skier between trees, flags)
// equals the upright MAME snapshot (224x256). Fixture: state of frame F
// (mame_fixture.py STATE=cur)
static void test_render_matches_mame(void) {
  create();
  for (const MameFrame &m : MAME_FRAMES) {
    memcpy(machine->charram, m.charram, sizeof(m.charram));
    publish(m.state);
    renderScreen();

    int bad = 0;
    for (int y = 0; y < 256; y++) {
      const uint32_t c = crc32((const uint8_t *)screen[PANEL_LINE0 + y], W * 2);
      bad += c != m.line_crc[y];
    }
    printf("frame %u: %d of 256 lines differ\n", m.frame, bad);
    if (bad) {
      char name[32];
      snprintf(name, sizeof(name), "alpine_%u", m.frame);
      writePpm(name);
    }
    TEST_ASSERT_EQUAL_INT(0, bad);
  }
}

// one solid red 16x16 sprite (sprite 0, characters 0-3 pen 1), rest black
static void publishSprite(uint8_t ramX, uint8_t ramY) {
  memset(machine->charram, 0, elevator::CHARRAM_SIZE);
  memset(machine->charram, 0xff, 32);

  static uint8_t st[0xd6a];
  memset(st, 0, sizeof(st));
  uint8_t *spr = st + 0xc00 + 0x60;
  uint8_t *pal = spr + 0x80;
  uint8_t *regs = pal + 0x80;   // scroll[6], colorbank[2], mode, prio
  spr[0] = ramX;                // sx = ramX - 1
  spr[1] = ramY;                // sy = 240 - ramY
  for (int i = 0; i < 64; i++) {
    pal[2 * i] = 0x01;          // black
    pal[2 * i + 1] = 0xff;
  }
  pal[2 * 1 + 1] = 0x3f;        // pen 1 red
  pal[2 * 1] = 0x00;
  regs[8] = 0x80;               // sprites on, tilemaps off
  regs[9] = 0x06;
  publish(st);
  renderScreen();
}

// ROT270: native (x, y) on panel line 16 + 255 - x, column y - 16.
// Sprite at native x 100..115, y 100..115 spans strips 19..21.
static void test_sprite_rot270(void) {
  create();
  publishSprite(101, 240 - 100);
  TEST_ASSERT_EQUAL_HEX16(RED, screen[171][84]);
  TEST_ASSERT_EQUAL_HEX16(RED, screen[156][99]);
  TEST_ASSERT_EQUAL_HEX16(RED, screen[160][90]);
  TEST_ASSERT_EQUAL_HEX16(0, screen[172][84]);
  TEST_ASSERT_EQUAL_HEX16(0, screen[155][84]);
  TEST_ASSERT_EQUAL_HEX16(0, screen[171][83]);
  TEST_ASSERT_EQUAL_HEX16(0, screen[171][100]);
}

// sprite at native x 250 wraps to x 0..9 (MAME draws at x and x - 256),
// clipped to native x 3..254
static void test_sprite_wrap_rot270(void) {
  create();
  publishSprite(251, 240 - 100);
  TEST_ASSERT_EQUAL_HEX16(RED, screen[16 + 255 - 250][90]);
  TEST_ASSERT_EQUAL_HEX16(RED, screen[16 + 255 - 254][90]);
  TEST_ASSERT_EQUAL_HEX16(0, screen[16 + 255 - 255][90]);
  TEST_ASSERT_EQUAL_HEX16(RED, screen[16 + 255 - 3][90]);
  TEST_ASSERT_EQUAL_HEX16(RED, screen[16 + 255 - 9][90]);
  TEST_ASSERT_EQUAL_HEX16(0, screen[16 + 255 - 2][90]);
  TEST_ASSERT_EQUAL_HEX16(0, screen[16 + 255 - 10][90]);
}

// MAME state blob -> live machine RAM and registers (emulation core view)
static void loadLive(const MameFrame &m) {
  const uint8_t *p = m.state;
  memcpy(&memory[elevator::TILEMAP_OFS], p, 0xc00); p += 0xc00;
  memcpy(&memory[elevator::COLSCROLL_OFS], p, 0x60); p += 0x60;
  const uint8_t *spr = p; p += 0x80;
  memcpy(&memory[elevator::PAL_OFS], p, 0x80); p += 0x80;
  memcpy(machine->scroll, p, 6); p += 6;
  memcpy(machine->colorbank, p, 2); p += 2;
  machine->video_mode = *p++;
  machine->priority = *p;
  const uint16_t page = (machine->video_mode & 0x04) ? 0x80 : 0;
  memcpy(&memory[elevator::SPR_OFS + page], spr, 0x80);
  memcpy(machine->charram, m.charram, sizeof(m.charram));
}

// d400-d403 after the vblank check equal MAME's registers of the frame:
// title (sprites stacked: ff ff 7f 01), play, skier on a flag (d403 02)
static void test_collision_matches_mame(void) {
  create();
  machine->selectCpu(elevator::MAIN_CPU, machine->maps[elevator::MAIN_CPU]);
  for (const MameFrame &m : MAME_FRAMES) {
    loadLive(m);
    machine->wrMain(0xd508, 0);   // clear
    machine->checkCollision();
    printf("frame %u: %02x %02x %02x %02x, MAME %02x %02x %02x %02x\n", m.frame,
           machine->rdMain(0xd400), machine->rdMain(0xd401), machine->rdMain(0xd402),
           machine->rdMain(0xd403), m.collision[0], m.collision[1], m.collision[2], m.collision[3]);
    for (uint8_t i = 0; i < 4; i++) {
      TEST_ASSERT_EQUAL_HEX8(m.collision[i], machine->rdMain(0xd400 + i));
    }
  }
  machine->wrMain(0xd508, 0);
  TEST_ASSERT_EQUAL_HEX8(0, machine->rdMain(0xd400));
  TEST_ASSERT_EQUAL_HEX8(0, machine->rdMain(0xd403));
}

// MAME's rough test passes sprites on both sides of the x wrap (sx 250
// and 5: int8 -6 and 5), its pixel test never runs for them: no hit
static void test_collision_across_wrap(void) {
  create();
  memset(machine->charram, 0xff, elevator::CHARRAM_SIZE);   // all opaque
  memset(&memory[elevator::SPR_OFS], 0, 0x100);
  uint8_t *spr = &memory[elevator::SPR_OFS];
  for (uint8_t n = 0; n < 32; n++) {
    spr[4 * n + 1] = 0;             // sy 240: off
  }
  spr[0] = 251; spr[1] = 240 - 100; // sprite 0 at sx 250
  spr[4] = 6; spr[5] = 240 - 100;   // sprite 1 at sx 5
  machine->video_mode = 0x80;       // sprites on, tilemaps off
  machine->wrMain(0xd508, 0);
  machine->checkCollision();
  TEST_ASSERT_EQUAL_HEX8(0, machine->rdMain(0xd400));
}
#endif

int main(int, char **) {
  UNITY_BEGIN();
#ifdef HAVE_ROM
  RUN_TEST(test_render_matches_mame);
  RUN_TEST(test_sprite_rot270);
  RUN_TEST(test_sprite_wrap_rot270);
  RUN_TEST(test_collision_matches_mame);
  RUN_TEST(test_collision_across_wrap);
#endif
  return UNITY_END();
}
