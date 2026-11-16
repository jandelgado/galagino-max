#include <stdio.h>
#include <string.h>
#include <unity.h>

// Jailbreak with its plain ROM and RAM served by the 6809 memory map:
// the game must do exactly what it did with its own address compare chains.
// RAM, CPU and sound state hash to the values recorded with the old
// handlers, in attract and with coin, start, stick and fire input. ROM
// headers come from romconv; without them the tests are skipped.
#if __has_include("../../src/machines/jailbrek/jailbrek_rom.h")
#define HAVE_ROM 1
#define GAME_JAILBREK
#include "../../src/emulation/lzma/LzmaDec.c"
#include "../../src/emulation/arena.cpp"
#include "../../src/emulation/blit.cpp"
#include "../../src/cpus/z80/Z80.c"
#include "../../src/cpus/m6809/m6809.c"
#include "../../src/emulation/sn76489.cpp"
#include "../../src/emulation/vlm5030.cpp"
#define private public
#define protected public
#include "../../src/machines/jailbrek/jailbrek.cpp"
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
static jailbrek *machine;
static unsigned int keys;

unsigned int Input::buttons_get(void) { return keys; }
bool Input::demoSoundsOff(void) { return false; }
unsigned char m6809_read(m6809_state *s, uint16_t a) { return machine->m6809_read(s, a); }
unsigned char m6809_read_opcode(m6809_state *s, uint16_t a) { return machine->m6809_read_opcode(s, a); }
void m6809_write(m6809_state *s, uint16_t a, uint8_t v) { machine->m6809_write(s, a, v); }
extern "C" {
unsigned char OpZ80_INL(unsigned short a) { return machine->opZ80(a); }
unsigned char OpPrefixZ80_INL(unsigned short a) { return machine->opPrefixZ80(a); }
unsigned char RdZ80(unsigned short a) { return machine->rdZ80(a); }
void WrZ80(unsigned short a, unsigned char v) { machine->wrZ80(a, v); }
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
static void boot() {
  static bool arena = false;
  if (!arena) {
    Arena::init();
    arena = true;
  }
  delete machine;
  machine = nullptr;
  Arena::reset();  // as the menu does between games
  Arena::reserve(&jailbrek_arena_plan);  // as main.cpp's switchTo()
  machine = new jailbrek();
  machine->init(&input, frame_buffer, sprites, memory);
  machine->reset();
  machine->start();
  machine->start();
}

// RAM, sound state and CPU registers after `frames` frames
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

  const jailbrek *m = machine;
  uint32_t h = 2166136261u;
  h = hash(h, memory, sizeof(memory));
  // registers only: m6809_state also holds ROM and map pointers
  const m6809_state &c = m->main_cpu;
  const uint32_t regs[] = {c.A, c.B, c.X, c.Y, c.U, c.S, c.PC, c.DP, c.CC, (uint32_t)c.total_cycles,
                           c.irq_pending, c.firq_pending, c.nmi_pending, c.halted};
  h = hash(h, regs, sizeof(regs));
  const uint32_t state[] = {m->main_cycles, m->nmi_line, m->irq_line, m->vlm_next};
  h = hash(h, state, sizeof(state));
  h = hash(h, m->ctrl, sizeof(m->ctrl));
  return hash(h, machine->soundregs, sizeof(machine->soundregs));
}

static void check(int frames, bool play, uint32_t expect) {
  const uint32_t h = run(frames, play);
  printf("jailbrek %d frames%s: hash 0x%08x, started %d\n", frames, play ? " play" : "", h,
         machine->game_started);
  TEST_ASSERT_EQUAL_HEX32(expect, h);
  TEST_ASSERT_TRUE(machine->game_started);
}

static void test_jailbrek(void) {
  check(6000, false, 0x86f3e21a);
  check(12000, true, 0x736a2433);
}

#include "../frame_trace.h"

// rendered frames, recorded before the cells / blit change
static void test_frames(void) {
  boot();
  checkFrames("jailbrek", machine, frame_buffer, keys, 0xf75749c2);
}

// column scroll mode, which the frames above never reach: forced in the
// snapshot of attract frames
static void test_frames_colscroll(void) {
  static const int FRAMES = 1500, EVERY = 25;
  boot();
  uint32_t h = 2166136261u;
  for (int f = 0; f < FRAMES; f++) {
    machine->run_frame();
    if (f % EVERY != EVERY - 1) {
      continue;
    }

    machine->prepare_frame();
    machine->video.ctrl[2] |= CTRL2_COLSCROLL;
    for (int strip = 0; strip < 36; strip++) {
      memset(frame_buffer, 0, machine->renderBuffer());
      machine->render_row(strip);
      h = frameBytesHash(h, frame_buffer, machine->renderBuffer());
    }
  }
  printf("jailbrek colscroll frames: 0x%08x\n", h);
#ifndef FRAME_RECORD
  TEST_ASSERT_EQUAL_HEX32(0x40524ff6, h);
#endif
}
#endif

int main(int, char **) {
  UNITY_BEGIN();
#ifdef HAVE_ROM
  RUN_TEST(test_jailbrek);
  RUN_TEST(test_frames);
  RUN_TEST(test_frames_colscroll);
#endif
  return UNITY_END();
}
