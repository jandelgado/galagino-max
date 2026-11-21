#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unity.h>

// Pole Position video on the host: the strip renderer against a port of
// MAME's zoom_sprite, road edge cases, the vblank latch, frame hashes of
// the attract. ROM headers come from romconv (./convert.sh polepos);
// without them the test is skipped.
#if __has_include("../../src/machines/polepos/polepos_gfx.h")
#define HAVE_ROM 1
#define ENABLE_POLEPOS
#define Z80_TABLES_INCLUDED
#include "../../src/emulation/lzma/LzmaDec.c"
#include "../../src/emulation/arena.cpp"
#include "../../src/emulation/blit.cpp"
#include "../../src/cpus/z80/Z80.c"
#include "../../src/emulation/z80_step.cpp"
#include "../../src/cpus/mb88xx/mb88xx.cpp"
#include "../../src/emulation/namco54.cpp"
#include "../../src/machines/namco54/namco54_program.cpp"
#include "../../src/emulation/biquad.cpp"
#include "../../src/emulation/namco52.cpp"
#include "../../src/machines/polepos/polepos_sound.cpp"
#define private public
#define protected public
#include "../../src/machines/mappedZ80.cpp"
#include "../../src/emulation/namco51.cpp"
#include "../../src/machines/polepos/polepos_customs.cpp"
#include "../../src/machines/polepos/polepos_video.cpp"
#include "../../src/machines/polepos/polepos_board.cpp"
#include "../../src/machines/polepos/polepos.cpp"
// last: z8000cpu.h's macros (RB, RW, SP, ...) would hit the other sources
#include "../../src/cpus/z8002/z8002.cpp"
#undef private
#undef protected
#endif

void setUp(void) {}
void tearDown(void) {}

#ifdef HAVE_ROM
using namespace polepos_video;

unsigned int Input::buttons_get(void) { return 0; }
bool Input::demoSoundsOff(void) { return false; }

static polepos *machine;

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

static const int STRIPS = 36;
static const int GUARD = 16;
static const uint16_t GUARD_WORD = 0xa55a;
static const int STRIP_WORDS = OUT_WIDTH * STRIP_LINES;

static Input input;
static unsigned short frame_buffer[OUT_WIDTH * 8];
static sprite_S sprites[128];
alignas(4) static unsigned char memory[RAMSIZE];
static uint32_t frame;

static void create(void) {
  static bool arenaUp = false;
  if (!arenaUp) {
    Arena::init();
    arenaUp = true;
  }
  delete machine;
  Arena::reserve(&polepos_arena_plan);
  machine = new polepos();
  machine->init(&input, frame_buffer, sprites, memory);
  machine->reset();
  machine->start();
  machine->start();
  frame = 0;
}

static void runTo(uint32_t f) {
  for (; frame < f; frame++) {
    machine->run_frame();
  }
}

static uint32_t fnv(uint32_t h, const uint8_t *p, uint32_t n) {
  for (uint32_t i = 0; i < n; i++) {
    h = (h ^ p[i]) * 16777619u;
  }
  return h;
}

// --- synthetic scenes: renderer only, alpha transparent, view RAM 0 ----

static const Roms &roms(void) { return machine->render->renderer.roms; }

static uint16_t alphaRam[32 * 32];
static uint16_t viewRam[64 * 16];

// a blank char in a colour whose pen 0 is clear: alpha draws nothing
static void clearAlpha(VideoState &v) {
  int code = 0;
  while (code < 256 && (roms().alpha[code][0] | roms().alpha[code][1] | roms().alpha[code][2] |
                        roms().alpha[code][3] | roms().alpha[code][4] | roms().alpha[code][5] |
                        roms().alpha[code][6] | roms().alpha[code][7])) {
    code++;
  }
  int color = 0;
  while (color < 64 && (roms().opaque[color] & 1)) {
    color++;
  }
  TEST_ASSERT_TRUE(code < 256 && color < 64);
  for (uint16_t &w : alphaRam) {
    w = (uint16_t)(code | color << 8);
  }
  v.chacl = true;
}

// the whole screen, OUT_WIDTH x 224, from strips with guard words around each
static void renderScreen(Renderer &r, const VideoState &v, uint16_t *screen) {
  static uint16_t buf[GUARD + STRIP_WORDS + GUARD];
  r.prepare(v);
  for (int row = FIRST_STRIP; row < FIRST_STRIP + VIS_LINES / STRIP_LINES; row++) {
    for (uint16_t &w : buf) {
      w = GUARD_WORD;
    }
    r.render(buf + GUARD, row, v, alphaRam, viewRam);
    for (int i = 0; i < GUARD; i++) {
      TEST_ASSERT_EQUAL_HEX16(GUARD_WORD, buf[i]);
      TEST_ASSERT_EQUAL_HEX16(GUARD_WORD, buf[GUARD + STRIP_WORDS + i]);
    }
    memcpy(screen + (row - FIRST_STRIP) * STRIP_WORDS, buf + GUARD, STRIP_WORDS * 2);
  }
}

// MAME polepos_v.cpp zoom_sprite + draw_sprites for one sprite, into a
// native 256 x 256 screen
static void mameSprite(uint16_t (*bmp)[NATIVE_WIDTH], const uint16_t *pos, const uint16_t *siz) {
  const int sx = (pos[1] & 0x3ff) - 0x40 + 4;
  const int sy = 512 - (pos[0] & 0x1ff) + 1;
  const int sizex = (siz[1] & 0x3f00) >> 8;
  const int sizey = (siz[0] & 0x3f00) >> 8;
  const int code = siz[0] & 0x7f;
  const bool big = siz[0] & 0x8000;
  int color = siz[1] & 0x3f;
  const int flipx = (siz[0] & 0x80) ? (big ? 0x1f : 0x0f) : 0;
  const uint16_t opaque = roms().opaque[64 + color];
  if (sy >= 128) {
    color |= 0x40;
  }
  const uint16_t *colors = roms().spriteColors + (color >> 6) * 1024 + (color & 0x3f) * 16;

  for (int y = 0; y <= sizey; y++) {
    const int yy = (sy + y) & 0x1ff;
    if (yy < 0x10 || yy >= 0xf0) {
      continue;
    }
    int dy = roms().scale[(y << 6) + sizey] & 0x1f;
    if (!big) {
      dy >>= 1;
    }
    int xx = sx & 0x3ff, s = 0;
    for (int offs = 0; offs < (big ? 0x40 : 0x20); offs++) {
      if (xx < 0x100) {
        const int px = offs / 2 ^ flipx;
        uint8_t pen = 0;
        if (big && code < roms().sprites32Count) {
          pen = roms().sprites32[code][dy * 4 + px / 8] >> (px % 8 * 4) & 15;
        } else if (!big) {
          pen = roms().sprites16[code][dy * 2 + px / 8] >> (px % 8 * 4) & 15;
        }
        if (opaque >> pen & 1) {
          bmp[yy][xx] = colors[pen];
        }
      }
      s = s + 1 + sizex;
      if (s & 0x40) {
        s &= 0x3f;
        xx = (xx + 1) & 0x3ff;
      }
    }
  }
}

// the sprite colour with the most opaque pens, the code with the most opaque pixels in it
static uint16_t bestColor(void) {
  int best = 0, most = -1;
  for (int c = 0; c < 64; c++) {
    const int n = __builtin_popcount(roms().opaque[64 + c]);
    if (n > most) {
      most = n;
      best = c;
    }
  }
  return (uint16_t)best;
}

static uint16_t bestCode(bool big, uint16_t opaque) {
  const int count = big ? roms().sprites32Count : 128, words = big ? 128 : 32;
  int best = 0, most = -1;
  for (int code = 0; code < count; code++) {
    const uint32_t *cells = big ? roms().sprites32[code] : roms().sprites16[code];
    int n = 0;
    for (int w = 0; w < words; w++) {
      for (int k = 0; k < 8; k++) {
        n += opaque >> (cells[w] >> (4 * k) & 15) & 1;
      }
    }
    if (n > most) {
      most = n;
      best = code;
    }
  }
  return (uint16_t)best;
}

static uint16_t base[VIS_LINES * OUT_WIDTH], got[VIS_LINES * OUT_WIDTH];
static uint16_t ref[256][NATIVE_WIDTH];

static void checkSprite(int sx, int sy, uint16_t posx, int sizex, int sizey, bool big, bool flip) {
  Renderer &r = machine->render->renderer;
  VideoState v = {};
  clearAlpha(v);
  memset(viewRam, 0, sizeof(viewRam));
  renderScreen(r, v, base);

  const uint16_t color = bestColor(), code = bestCode(big, roms().opaque[64 + color]);
  v.spritePos[0] = (uint16_t)((512 + 1 - sy) & 0x1ff);
  v.spritePos[1] = posx ? posx : (uint16_t)((sx + 0x40 - 4) & 0x3ff);
  v.spriteSize[0] = (uint16_t)(sizey << 8 | code | (flip ? 0x80 : 0) | (big ? 0x8000 : 0));
  v.spriteSize[1] = (uint16_t)(sizex << 8 | color);
  renderScreen(r, v, got);

  for (int y = 0; y < 256; y++) {
    for (int x = 0; x < NATIVE_WIDTH; x++) {
      ref[y][x] = 1;   // not drawn
    }
  }
  mameSprite(ref, v.spritePos, v.spriteSize);
  int drawn = 0;
  for (int l = 0; l < VIS_LINES; l++) {
    for (int c = 0; c < OUT_WIDTH; c++) {
      const uint16_t want = ref[l + VIS_TOP][c + CROP_LEFT] == 1 ? base[l * OUT_WIDTH + c] : ref[l + VIS_TOP][c + CROP_LEFT];
      drawn += ref[l + VIS_TOP][c + CROP_LEFT] != 1;
      if (want != got[l * OUT_WIDTH + c]) {
        printf("sx %d sy %d posx %x size %d/%d big %d: line %d col %d\n", sx, sy, posx, sizex, sizey, big, l, c);
        TEST_ASSERT_EQUAL_HEX16(want, got[l * OUT_WIDTH + c]);
      }
    }
  }
  printf("sx %d sy %d posx %x size %d/%d big %d flip %d: %d pixels\n", sx, sy, posx, sizex, sizey, big, flip, drawn);
}

static void test_sprite_edges(void) {
  create();
  const int SY_STRIPS_15_16 = (15 - FIRST_STRIP) * STRIP_LINES + VIS_TOP + 4;
  for (int big = 0; big < 2; big++) {
    for (int size : {0, 63}) {
      checkSprite(-40, SY_STRIPS_15_16, 0, size, size, big, false);
      checkSprite(230, SY_STRIPS_15_16, 0, size, size, big, true);
      checkSprite(0, 100, 0x3ff, size, size, big, false);    // posmem[1] 0x3ff: right of the screen
      checkSprite(100, 10, 0, size, size, big, false);       // starts above the screen
      checkSprite(100, 230, 0, size, size, big, big);        // crosses the bottom edge
      checkSprite(100, 120, 0, 0, size, big, false);         // 128V inside the sprite
    }
  }
}

// x offset bit 0x200: the road ROMs are off, pen 0 of the line's palette
static void test_road_blank(void) {
  create();
  Renderer &r = machine->render->renderer;
  VideoState v = {};
  clearAlpha(v);
  const uint8_t PAL = 3;
  memset(v.roadPal, PAL, sizeof(v.roadPal));
  for (uint16_t &x : v.roadX) {
    x = 0x200;
  }
  renderScreen(r, v, got);
  for (int l = polepos_video::LINE_128V - VIS_TOP; l < VIS_LINES; l++) {
    for (int c = 0; c < OUT_WIDTH; c++) {
      TEST_ASSERT_EQUAL_HEX16(roms().roadColors[PAL * 64], got[l * OUT_WIDTH + c]);
    }
  }
}

// the gear box, lower right: L or H, the rest of the screen untouched
static void test_gear_box(void) {
  create();
  Renderer &r = machine->render->renderer;
  VideoState v = {};
  clearAlpha(v);
  static uint16_t low[VIS_LINES * OUT_WIDTH], high[VIS_LINES * OUT_WIDTH];
  renderScreen(r, v, base);
  v.gear = GEAR_LOW;
  renderScreen(r, v, low);
  v.gear = GEAR_HIGH;
  renderScreen(r, v, high);

  const int top = GEAR_BOX_Y - VIS_TOP, left = GEAR_BOX_X - CROP_LEFT;
  int differ = 0;
  for (int l = 0; l < VIS_LINES; l++) {
    for (int c = 0; c < OUT_WIDTH; c++) {
      const int i = l * OUT_WIDTH + c;
      const bool inBox = l >= top && l < top + GEAR_BOX && c >= left && c < left + GEAR_BOX;
      if (!inBox) {
        TEST_ASSERT_EQUAL_HEX16(base[i], low[i]);
        TEST_ASSERT_EQUAL_HEX16(base[i], high[i]);
        continue;
      }
      differ += low[i] != high[i];
    }
  }
  TEST_ASSERT_NOT_EQUAL(0, low[top * OUT_WIDTH + left]);    // frame
  TEST_ASSERT_NOT_EQUAL(0, high[top * OUT_WIDTH + left]);
  TEST_ASSERT_GREATER_THAN(8, differ);                      // L vs H
}

// prepare_frame() renders what the last line 240 latched, not live RAM
static void test_seqlock(void) {
  create();
  uint16_t *sprite16 = (uint16_t *)(memory + polepos::SPRITE_OFS);
  sprite16[0x380] = 0x1234;
  machine->hscroll = 0x55;
  machine->publishVideo();
  sprite16[0x380] = 0x4321;
  machine->hscroll = 0x66;
  machine->prepare_frame();
  TEST_ASSERT_EQUAL_HEX16(0x1234, machine->render->video.spritePos[0]);
  TEST_ASSERT_EQUAL_HEX16(0x55, machine->render->video.hscroll);
}

static uint32_t frameHash() {
  uint32_t h = 2166136261u;
  machine->prepare_frame();
  for (short row = 0; row < STRIPS; row++) {
    memset(frame_buffer, 0, sizeof(frame_buffer));
    machine->render_row(row);
    h = fnv(h, (const uint8_t *)frame_buffer, sizeof(frame_buffer));
  }
  return h;
}

// rendered attract frames, recorded from this code after the MAME check
static void test_frame_hashes(void) {
  static const struct { uint32_t frame, hash; } EXPECTED[] = {
      {600, 0xcd0d232c}, {1500, 0xa9f0fad4}, {2400, 0x1439eb9a}};
  create();
  for (const auto &e : EXPECTED) {
    runTo(e.frame);
    const uint32_t h = frameHash();
    printf("frame %u hash 0x%08x\n", e.frame, h);
    TEST_ASSERT_EQUAL_HEX32(e.hash, h);
  }
}
#endif

int main(int, char **) {
  UNITY_BEGIN();
#ifdef HAVE_ROM
  RUN_TEST(test_sprite_edges);
  RUN_TEST(test_road_blank);
  RUN_TEST(test_gear_box);
  RUN_TEST(test_seqlock);
  RUN_TEST(test_frame_hashes);
#endif
  return UNITY_END();
}
