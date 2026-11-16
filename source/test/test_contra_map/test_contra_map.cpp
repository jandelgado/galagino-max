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
#endif

int main(int, char **) {
  UNITY_BEGIN();
#ifdef HAVE_ROM
  RUN_TEST(test_contra);
#endif
  return UNITY_END();
}
