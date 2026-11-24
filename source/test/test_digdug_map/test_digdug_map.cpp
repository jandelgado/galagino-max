#include <stdio.h>
#include <string.h>
#include <unity.h>

// Dig Dug with the ROM of its three CPUs and their shared RAM served by the
// memory map (mappedZ80): the game must do exactly what it did with its own
// address compare chain. RAM and the three CPUs hash to the values recorded
// with the old handlers, in attract and with coin, start, stick and fire
// input. ROM headers come from romconv; without them the test is skipped.
#if __has_include("../../src/machines/digdug/digdug_rom1.h")
#define HAVE_ROM 1
#define ENABLE_DIGDUG
#include "../../src/emulation/lzma/LzmaDec.c"
#include "../../src/emulation/arena.cpp"
#include "../../src/emulation/blit.cpp"
#include "../../src/cpus/z80/Z80.c"
#include "../../src/emulation/namco_wsg.cpp"
#include "../../src/machines/tileaddr.cpp"
#define private public
#define protected public
#include "../../src/machines/mappedZ80.cpp"
#include "../../src/machines/digdug/digdug.cpp"
#undef private
#undef protected
#endif

void setUp(void) {}
void tearDown(void) {}

#ifdef HAVE_ROM
static Input input;
static unsigned short frame_buffer[240 * 8];
static sprite_S sprites[128];
static unsigned char memory[RAMSIZE];
static machineBase *machine;
static unsigned int keys;

unsigned int Input::buttons_get(void) { return keys; }
bool Input::demoSoundsOff(void) { return false; }
#ifdef MAP_PROBE
static uint32_t probe[3][3][64];
#define PROBE(k) probe[machine->current_cpu][k][a >> 10]++
#else
#define PROBE(k)
#endif
extern "C" {
unsigned char OpZ80_INL(unsigned short a) { PROBE(0); return machine->opZ80(a); }
unsigned char OpPrefixZ80_INL(unsigned short a) { PROBE(0); return machine->opPrefixZ80(a); }
unsigned char RdZ80(unsigned short a) { PROBE(1); return machine->rdZ80(a); }
void WrZ80(unsigned short a, unsigned char v) { PROBE(2); machine->wrZ80(a, v); }
unsigned char InZ80(unsigned short p) { return machine->inZ80(p); }
void OutZ80(unsigned short p, unsigned char v) { machine->outZ80(p, v); }
void PatchZ80(Z80 *) {}
word LoopZ80(Z80 *) { return INT_NONE; }
}

// FNV-1a
static uint32_t hash(uint32_t h, const void *p, uint32_t n) {
  const uint8_t *b = (const uint8_t *)p;
  for (uint32_t i = 0; i < n; i++) {
    h = (h ^ b[i]) * 16777619u;
  }
  return h;
}

// the machine's lifecycle as emulation_start() runs it
template <class M> static void boot(void) {
  static bool arena = false;
  if (!arena) {
    Arena::init();
    arena = true;
  }
  delete machine;
  Arena::reset();  // as the menu does between games
  machine = new M();
  machine->init(&input, frame_buffer, sprites, memory);
  machine->reset();
  machine->start();
  machine->start();
}

// RAM, sound registers and the three CPUs after `frames` frames
template <class M> static uint32_t run(int frames, bool play) {
  boot<M>();
  uint32_t seed = 3;
  for (int f = 0; f < frames; f++) {
    keys = 0;
    if (play) {
      seed = seed * 1664525u + 1013904223u;
      static const unsigned int dirs[4] = {BUTTON_UP, BUTTON_DOWN, BUTTON_LEFT, BUTTON_RIGHT};
      keys = f % 2400 >= 400 && f % 2400 < 410 ? BUTTON_COIN : 0;
      keys |= f % 2400 >= 500 && f % 2400 < 510 ? BUTTON_START : 0;
      keys |= f % 2400 > 600 ? dirs[(seed >> 20) & 3] : 0;
      keys |= f % 2400 > 600 && ((seed >> 24) & 3) == 0 ? BUTTON_FIRE : 0;
    }
    machine->run_frame();
  }
  keys = 0;

  uint32_t h = 2166136261u;
  for (int c = 0; c < 3; c++) {
    h = hash(h, &machine->cpu[c], offsetof(Z80, R) + 1);
  }
  h = hash(h, memory, sizeof(memory));
  return hash(h, machine->soundregs, sizeof(machine->soundregs));
}

template <class M> static void check(const char *name, int frames, bool play, uint32_t expect) {
#ifdef MAP_PROBE
  memset(probe, 0, sizeof(probe));
#endif
  const uint32_t h = run<M>(frames, play);
  printf("%s %d frames%s: hash 0x%08x, started %d\n", name, frames, play ? " play" : "", h,
         machine->game_started);
#ifdef MAP_PROBE
  for (int c = 0; c < 3; c++) {
    for (int k = 0; k < 3; k++) {
      printf("probe %s cpu %d kind %d:", name, c, k);
      for (int p = 0; p < 64; p++) {
        if (probe[c][k][p]) {
          printf(" %04x=%u", p << 10, probe[c][k][p]);
        }
      }
      printf("\n");
    }
  }
#else
  TEST_ASSERT_EQUAL_HEX32(expect, h);
  TEST_ASSERT_TRUE(machine->game_started);
#endif
}

static void test_digdug(void) {
  check<digdug>("digdug", 6000, false, 0x3c31b2a2);
  check<digdug>("digdug", 12000, true, 0x9c67cbb3);
}

#include "../frame_trace.h"

// The game never flips a sprite in x and y at once, nor sets the latch's
// fg color mode (bit 2) or hides the playfield (bit 3): this run forces
// them, every flip combination on every sprite (2x2 ones included),
// including the ones off the left and right edge. Only from hashed frame
// 20 (frame 524, in play) on: writes to the flip RAM during the boot RAM
// test fail it, the game then stays on "RAM 4L".
static void forceFlips(machineBase *m, int n) {
  if (n < 20) {
    return;
  }
  for (int idx = 0; idx < 64; idx++) {
    memory[0x1b80 + 2 * idx] = (memory[0x1b80 + 2 * idx] & ~3) | (n & 3);
  }
  digdug *d = (digdug *)m;
  d->digdug_video_latch = (d->digdug_video_latch & ~0x0c) | (n & 0x0c);
}

// rendered frames, recorded before the shared blit code, re-recorded with
// the doubled sprite fix, the MAME wrap and the 1 px column fix. Forced run
// before those: 0x6163db2d, the same on the old render code (d5faac56) and on
// blit (e24af632).
static void test_frames(void) {
  boot<digdug>();
  checkFrames("digdug", machine, frame_buffer, keys, 0x3df75ca7);
  boot<digdug>();
  checkFrames("digdug forced", machine, frame_buffer, keys, 0xc71da8cc, forceFlips);
}

// Sprite parts against expectations derived by hand from MAME's
// digdug_state::draw_sprites: size = code bit 7,
// sx = posram[1] - 40 + 1, sy = ((256 - posram[0] + 1 - 16 * size) & 0xff)
// - 32, part (x, y) at MAME screen ((sx + 16 * x) & 0xff, sy + 16 * y) and
// again 256 further right, code + gfx_offs[y ^ flipy][x ^ flipx] (flpram
// bit 0 = flipx, bit 1 = flipy, bits 2-7 unused), clipped to MAME x 16-271.
// ROT90: MAME x is our row, MAME y runs against our column: column =
// MAME_TO_COL - y. MAME_TO_COL (208): ROT90 over 224 lines, MAME line y is
// column 223 - y, a sprite covers 16 lines; measured against MAME snapshots.
struct DigdugPart {
  int x, y, code;
};

static int digdugMameParts(const uint8_t raw_code, uint8_t flp, uint8_t pos0, uint8_t pos1,
                           DigdugPart *out) {
  static const int gfx_offs[2][2] = {{0, 1}, {2, 3}};
  static const int MAME_TO_COL = 208;
  const int size = raw_code >> 7;
  const int code = size ? (raw_code & 0xc0) | ((raw_code & ~0xc0) << 2 & 0xff) : raw_code;
  const int flipx = flp & 1, flipy = (flp >> 1) & 1;
  const int sx = pos1 - 40 + 1;
  const int sy = ((256 - pos0 + 1 - 16 * size) & 0xff) - 32;
  int n = 0;
  for (int y = 0; y <= size; y++) {
    for (int x = 0; x <= size; x++) {
      for (int copy = 0; copy < 2; copy++) {
        const int mx = ((sx + 16 * x) & 0xff) + 256 * copy, my = sy + 16 * y;
        const int col = MAME_TO_COL - my;
        if (mx + 16 <= 16 || mx > 271 || col <= -16 || col >= 224) continue;
        out[n].x = col;
        out[n].y = mx;
        out[n].code = (code + gfx_offs[y ^ (size * flipy)][x ^ (size * flipx)]) & 0xff;
        n++;
      }
    }
  }
  return n;
}

// one sprite at idx 0, every other one hidden: prepare_frame's entries
// must be MAME's visible parts (any order)
static void checkDigdugSprite(uint8_t raw_code, uint8_t flp, uint8_t pos0, uint8_t pos1) {
  for (int idx = 0; idx < 64; idx++) memory[0x1b81 + 2 * idx] = 2;  // hidden
  memory[0x0b80] = raw_code;
  memory[0x0b81] = 0;
  memory[0x1b80] = flp;
  memory[0x1b81] = 0;
  memory[0x1380] = pos0;
  memory[0x1381] = pos1;
  machine->prepare_frame();

  DigdugPart expect[8];
  const int n = digdugMameParts(raw_code, flp, pos0, pos1, expect);
  char msg[80];
  snprintf(msg, sizeof(msg), "code %02x flp %02x pos %d %d", raw_code, flp, pos0, pos1);
  TEST_ASSERT_EQUAL_MESSAGE(n, machine->active_sprites, msg);
  for (int i = 0; i < n; i++) {
    int found = 0;
    for (int s = 0; s < machine->active_sprites; s++) {
      const sprite_S &spr = machine->sprite[s];
      if (spr.x == expect[i].x && spr.y == expect[i].y && spr.code == expect[i].code &&
          (spr.flags & 3) == (flp & 3)) {
        found++;
      }
    }
    TEST_ASSERT_EQUAL_MESSAGE(1, found, msg);
  }
}

// 2x2 (code bit 7) and single sprites, every flip, flpram bits 2-7 set
// (they must not double a sprite), one 2x2 sprite half off the left edge,
// MAME's wrap at 256 in both directions and its clip at MAME x 16 / 271.
static void test_sprite_parts(void) {
  boot<digdug>();
  static const uint8_t POS[][2] = {{100, 139}, {0, 139}, {1, 139}, {250, 139},
                                   {100, 30}, {100, 45}, {100, 39}, {100, 255}};
  for (int flip = 0; flip < 4; flip++) {
    for (unsigned p = 0; p < sizeof(POS) / sizeof(POS[0]); p++) {
      checkDigdugSprite(0x81, 0xfc | flip, POS[p][0], POS[p][1]);
      checkDigdugSprite(0x01, 0xfc | flip, POS[p][0], POS[p][1]);
    }
  }
}

#ifdef LED_PIN
#include "../led_trace.h"

// LED colors per frame and menu colors, recorded before the LED helpers
// sprites 0 (color `under`) and 1 (color `over`, drawn on top) with code
// `code` at the same place, the playfield off, rendered to `out`
static unsigned short screen[288][224];
static void renderTwo(uint8_t code, uint8_t under, uint8_t over) {
  digdug *d = static_cast<digdug *>(machine);
  d->digdug_video_latch = 8;  // no playfield
  memset(memory, 0x24, 0x400);  // blank characters
  for (int idx = 0; idx < 64; idx++) memory[0x1b81 + 2 * idx] = 2;  // hidden
  for (int idx = 0; idx < 2; idx++) {
    memory[0x0b80 + 2 * idx] = code;
    memory[0x0b81 + 2 * idx] = idx ? over : under;
    memory[0x1b80 + 2 * idx] = 0;
    memory[0x1b81 + 2 * idx] = over == 0xff && idx ? 2 : 0;
    memory[0x1380 + 2 * idx] = 100;
    memory[0x1381 + 2 * idx] = 139;
  }
  machine->prepare_frame();
  for (int row = 0; row < 36; row++) {
    memset(frame_buffer, 0, sizeof(frame_buffer));
    machine->render_row(row);
    for (int y = 0; y < 8; y++) memcpy(screen[8 * row + y], frame_buffer + 224 * y, 224 * 2);
  }
}

// MAME transmask: a digdug sprite pen is transparent only where its
// sprite PROM entry is 0x0f. Color 3 (entries 15, 0, 6, 5) has pen 1 black
// but opaque: it covers the sprite below (the player's outline). Color 9
// draws pens 1 (red) and 3.
static void test_sprite_black_pen(void) {
  boot<digdug>();
  static unsigned short below[288][224];
  int covered = 0;
  for (int code = 0; code < 64; code++) {
    renderTwo(code, 9, 0xff);
    memcpy(below, screen, sizeof(below));
    renderTwo(code, 9, 3);
    for (int y = 0; y < 288; y++) {
      for (int x = 0; x < 224; x++) {
        covered += screen[y][x] == 0 && below[y][x] != 0;
      }
    }
  }
  TEST_ASSERT_GREATER_THAN_INT(0, covered);
}

static void test_leds(void) {
  boot<digdug>();
  checkLeds("digdug", machine, keys, digdug::MENU_LEDS, 0x6f0a1f8d, 0x526d54b4);
}
#endif
#endif

int main(int, char **) {
  UNITY_BEGIN();
#ifdef HAVE_ROM
  RUN_TEST(test_digdug);
  RUN_TEST(test_frames);
  RUN_TEST(test_sprite_parts);
  RUN_TEST(test_sprite_black_pen);
#ifdef LED_PIN
  RUN_TEST(test_leds);
#endif
#endif
  return UNITY_END();
}
