#include <stddef.h>
#include <stdio.h>
#include <string.h>
#include <unity.h>

// Boulder Dash with its plain RAM and ROM served by the 6502 memory map: the
// game must do exactly what it did with its own address compare chains.
// RAM, both CPUs, sound registers and latches hash to the values recorded
// with the old handlers, in attract and with coin, start, stick and fire
// input. ROM headers come from romconv; without them the tests are skipped.
#if __has_include("../../src/machines/cbdash/cbdash_rom_main.h")
#define HAVE_ROM 1
#define ENABLE_CBDASH
#include "../../src/emulation/lzma/LzmaDec.c"
#include "../../src/emulation/arena.cpp"
#include "../../src/cpus/z80/Z80.c"  // machineBase::reset
#include "../../src/cpus/m6502/m6502.c"
#include "../../src/emulation/sid.cpp"
#include "../../src/emulation/sidplayer.cpp"
#include "../../src/emulation/ay8910.cpp"
#define private public
#define protected public
#include "../../src/machines/cbdash/cbdash.cpp"
#include "../ay_state.h"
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
static cbdash *machine;
static unsigned int keys;

unsigned int Input::buttons_get(void) { return keys; }
bool Input::demoSoundsOff(void) { return false; }

// Z80 callbacks of machineBase, not used by a 6502 machine
extern "C" {
unsigned char OpZ80_INL(unsigned short) { return 0; }
unsigned char OpPrefixZ80_INL(unsigned short) { return 0; }
unsigned char RdZ80(unsigned short) { return 0; }
void WrZ80(unsigned short, unsigned char) {}
unsigned char InZ80(unsigned short) { return 0; }
void OutZ80(unsigned short, unsigned char) {}
void PatchZ80(Z80 *) {}
word LoopZ80(Z80 *) { return INT_QUIT; }
}

// FNV-1a
static uint32_t hash(uint32_t h, const void *data, size_t n) {
  const uint8_t *p = (const uint8_t *)data;
  for (size_t i = 0; i < n; i++) {
    h = (h ^ p[i]) * 16777619u;
  }
  return h;
}

static uint32_t hashCpu(uint32_t h, const m6502_t &c) {
  const uint32_t regs[] = {c.pc, c.a, c.x, c.y, c.sp, c.p, c.irq, c.nmi};
  return hash(h, regs, sizeof(regs));
}

// the machine's lifecycle as emulation_start() runs it
static void boot(void) {
  static bool arena = false;
  if (!arena) {
    Arena::init();
    arena = true;
  }
  delete machine;
  machine = nullptr;
  Arena::reset();  // as the menu does between games
  machine = new cbdash();
  machine->init(&input, frame_buffer, sprites, memory);
  machine->reset();
  machine->start();
  machine->start();
}

// RAM, CPU registers, sound registers and latches after `frames` frames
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

  cbdash *m = machine;
  uint32_t h = hashCpu(2166136261u, m->cpu_main);
  h = hashCpu(h, m->cpu_audio);
  h = hash(h, m->main_ram, cbdash::MAIN_RAM_SIZE);
  h = hash(h, memory, sizeof(memory));
  h = hash(h, m->palette_ram, sizeof(m->palette_ram));
  uint8_t soundregs[SOUNDREGS_SIZE];
  aySoundregs(m->ay, soundregs, WITH_PORTS);
  h = hash(h, soundregs, sizeof(soundregs));
  h = hash(h, m->ay_addr, sizeof(m->ay_addr));
  const uint32_t state[] = {m->ccb,         m->sound_latch,      m->sound_latch2,  m->sound_ack,
                            m->audio_nmi_enable, m->audio_reset, m->dongle_latch, m->coin_prev,
                            m->draw_cam_x,  m->draw_cam_y,       m->draws,         m->draw_frame,
                            m->tick_frames, m->publish_skips,    m->frame,         m->music_request};
  h = hash(h, state, sizeof(state));
  printf("cbdash %d frames%s: hash 0x%08x\n", frames, play ? " play" : "", h);
  return h;
}

static void test_cbdash(void) {
  const uint32_t attract = run(6000, false);
  const uint32_t attract2 = run(12000, false);
  const uint32_t play = run(12000, true);
  TEST_ASSERT_EQUAL_HEX32(0x0c931902, attract);
  TEST_ASSERT_EQUAL_HEX32(0xc9e364af, attract2);
  TEST_ASSERT_EQUAL_HEX32(0x4d035d23, play);
}
#endif

int main(int, char **) {
  UNITY_BEGIN();
#ifdef HAVE_ROM
  RUN_TEST(test_cbdash);
#endif
  return UNITY_END();
}
