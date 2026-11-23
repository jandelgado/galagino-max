#include <stdio.h>
#include <string.h>
#include <unity.h>

// Contra with its plain ROM and RAM served by the 6809 memory map: the game
// must do exactly what it did with its own address compare chains. RAM, CPU
// and chip state hash to the values recorded with the old handlers, in
// attract and with coin, start, stick and fire input. ROM headers come from
// romconv; without them the tests are skipped.
#if __has_include("../../src/machines/contra/contra_rom_main.h")
#define HAVE_ROM 1
#define ENABLE_CONTRA
#include "../../src/emulation/lzma/LzmaDec.c"
#include "../../src/emulation/arena.cpp"
#include "../../src/emulation/blit.cpp"
#include "../../src/cpus/m6809/m6809.c"
#include "../../src/cpus/m6502/m6502.c"
#include "../../src/emulation/sid.cpp"
#include "../../src/emulation/sidplayer.cpp"
#define private public
#define protected public
#include "../../src/machines/contra/contra.cpp"
#undef private
#undef protected
#endif

void setUp(void) {}
void tearDown(void) {}

#ifdef HAVE_ROM
static Input input;
static unsigned short frame_buffer[256 * 8];
static sprite_S sprites[128];
static unsigned char memory[RAMSIZE];
static contra *machine;
static unsigned int keys;

unsigned int Input::buttons_get(void) { return keys; }
bool Input::demoSoundsOff(void) { return false; }
extern "C" void ResetZ80(Z80 *) {}
unsigned char m6809_read(m6809_state *s, uint16_t a) { return machine->m6809_read(s, a); }
unsigned char m6809_read_opcode(m6809_state *s, uint16_t a) { return machine->m6809_read_opcode(s, a); }
void m6809_write(m6809_state *s, uint16_t a, uint8_t v) { machine->m6809_write(s, a, v); }

// FNV-1a
static uint32_t hash(uint32_t h, const void *p, uint32_t n) {
  const uint8_t *b = (const uint8_t *)p;
  for (uint32_t i = 0; i < n; i++) {
    h = (h ^ b[i]) * 16777619u;
  }
  return h;
}

// the machine's lifecycle as emulation_start() runs it
static void boot() {
  static bool arena = false;
  if (!arena) {
    Arena::init();
    arena = true;
  }
  delete machine;
  machine = nullptr;
  Arena::reset();  // as the menu does between games
  Arena::reserve(&contra_arena_plan);  // as main.cpp's switchTo()
  machine = new contra();
  machine->init(&input, frame_buffer, sprites, memory);
  machine->reset();
  machine->start();
  machine->start();
}

// RAM, chip state and CPU registers after `frames` frames
static uint32_t run(int frames, bool play) {
  boot();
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

  const contra *m = machine;
  uint32_t h = 2166136261u;
  h = hash(h, m->ram, CONTRA_RAM_END);
  // registers only: m6809_state also holds ROM and map pointers
  const m6809_state &c = m->main_cpu;
  const uint32_t regs[] = {c.A, c.B, c.X, c.Y, c.U, c.S, c.PC, c.DP, c.CC, (uint32_t)c.total_cycles,
                           c.irq_pending, c.firq_pending, c.nmi_pending, c.halted};
  h = hash(h, regs, sizeof(regs));
  const uint32_t state[] = {m->bank, m->irq_line, m->product, m->quotient, m->remainder, m->snd_wr};
  h = hash(h, state, sizeof(state));
  h = hash(h, m->ctrl, sizeof(m->ctrl));
  h = hash(h, m->math_regs, sizeof(m->math_regs));
  h = hash(h, (const void *)m->snd_ring, sizeof(m->snd_ring));
  return h;
}

static void check(int frames, bool play, uint32_t expect) {
  const uint32_t h = run(frames, play);
  printf("contra %d frames%s: hash 0x%08x, started %d\n", frames, play ? " play" : "", h,
         machine->game_started);
  TEST_ASSERT_EQUAL_HEX32(expect, h);
  TEST_ASSERT_TRUE(machine->game_started);
}

static void test_contra(void) {
  check(6000, false, 0x480b9ccc);
  check(12000, true, 0x949f5002);
}

#include "../frame_trace.h"

#ifdef FRAME_RECORD
// coverage of the sprite blocks drawn (last prepare_frame), printed while
// recording: flips, blocks crossing the panel edges (columns 0 / 224,
// native X 40 = HUD edge, X 280 = bottom line) and the strip edges
static int flips[4], edges[5], scrolls[2];
static void tally(contra *m) {
  for (int i = 0; i < m->block_count; i++) {
    const contra::SpriteBlock &b = m->blocks[i];
    flips[(b.flags >> 1) & 3]++;
    edges[0] += b.col < 0;
    edges[1] += b.col + 8 > WIDTH;
    edges[2] += b.x < HUD_END;
    edges[3] += b.x + 8 > NATIVE_W;
    edges[4] += ((b.x + TOP) & 7) != 0;
  }
  for (int c = 0; c < 2; c++) {
    const uint8_t *r = m->video->ctrl[c];
    scrolls[c] += ((r[0] - SCROLL_X_BIAS - TOP) & 7) != 0 && (r[2] & 7) != 0;
  }
}
static void printTally(const char *name) {
  printf("%s: sprite blocks flips none %d x %d y %d xy %d, edges left %d right %d hud %d bottom %d "
         "strip %d, frames with both scrolls inside a tile %d / %d\n",
         name, flips[0], flips[1], flips[2], flips[3], edges[0], edges[1], edges[2], edges[3],
         edges[4], scrolls[0], scrolls[1]);
  memset(flips, 0, sizeof(flips));
  memset(edges, 0, sizeof(edges));
  memset(scrolls, 0, sizeof(scrolls));
}
#else
static void tally(contra *) {}
static void printTally(const char *) {}
#endif

static void natural(machineBase *m, int n) {
  if (n > 0) {
    tally((contra *)m);
  }
}

// K007121 sprite list: 5 bytes per entry, byte 0 code, 1 color + code bank,
// 2 y, 3 x, 4 size (bits 1-3), flip x / y (bits 4, 5), x msb (bit 0). After
// boot this run cycles size and flips of every entry, moves entries 0-4 of
// both lists over the panel edges (columns 0 / 224: y 236 / 20 / 250, native
// X 40 and 280: x 252 + msb / 236), scrolls both layers to offsets inside a
// tile and changes the code bank and color registers. Periods coprime.
static void forceVideo(machineBase *m, int n) {
  if (n < 20) {
    return;
  }
  contra *cm = (contra *)m;
  tally(cm);
  contra::VideoState &v = cm->vblank->data;
  static const uint8_t SIZES[5] = {0x06, 0x02, 0x04, 0x00, 0x08};
  static const uint8_t Y[7] = {236, 20, 250, 120, 228, 8, 200};
  static const uint8_t X[5] = {252, 236, 100, 246, 230};
  static const uint8_t X_MSB[5] = {1, 0, 0, 1, 0};
  for (int c = 0; c < 2; c++) {
    for (int i = 0; i < 0x800 / 5; i++) {
      uint8_t *s = v.sprites[c] + 5 * i;
      s[4] = (uint8_t)((s[4] & 0xc1) | (((i + n) & 3) << 4) | SIZES[(i + n + c) % 5]);
    }
    for (int i = 0; i < 5; i++) {
      uint8_t *s = v.sprites[c] + 5 * i;
      const int k = n + 2 * i + c;
      s[0] = (uint8_t)(n * 13 + i * 61);
      s[1] = (uint8_t)(((n + i) & 0x0f) << 4 | (s[1] & 0x0f));
      s[2] = Y[k % 7];
      s[3] = X[k % 5];
      s[4] = (uint8_t)((s[4] & 0xc0) | X_MSB[k % 5] | (((n / 5 + i) & 3) << 4) | SIZES[(k / 3) % 5]);
    }
    uint8_t *r = v.ctrl[c];
    r[0] = (uint8_t)(n * (37 + 8 * c));
    r[2] = (uint8_t)(n * (53 + 18 * c));
    r[3] = (uint8_t)((r[3] & ~1) | ((n / 7 + c) & 1));
    r[6] = (uint8_t)((r[6] & ~0x30) | ((n / 3 + c) & 3) << 4);
  }
}

// rendered frames, recorded before the shared blit code
static const uint32_t FRAMES_HASH = 0x565f3406, FORCED_HASH = 0x2d159136;

static void test_frames(void) {
  boot();
  checkFrames("contra", machine, frame_buffer, keys, FRAMES_HASH, natural);
  printTally("contra");
  boot();
  checkFrames("contra forced", machine, frame_buffer, keys, FORCED_HASH, forceVideo);
  printTally("contra forced");
}
#endif

int main(int, char **) {
  UNITY_BEGIN();
#ifdef HAVE_ROM
  RUN_TEST(test_contra);
  RUN_TEST(test_frames);
#endif
  return UNITY_END();
}
