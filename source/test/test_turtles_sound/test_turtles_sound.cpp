#include <stdio.h>
#include <stdlib.h>
#include <unity.h>

#if __has_include("../../src/machines/turtles/turtles_main_rom.h")
#define HAVE_ROM 1
#define ENABLE_TURTLES
#include "../../src/emulation/lzma/LzmaDec.c"
#include "../../src/emulation/arena.cpp"
#include "../../src/emulation/blit.cpp"
#include "../../src/cpus/z80/Z80.c"
#include "../../src/emulation/ay8910.cpp"
#include "../../src/machines/tileaddr.cpp"
#define private public
#define protected public
#include "../../src/machines/mappedZ80.cpp"
#define Z80_TABLES_INCLUDED
#include "../../src/emulation/z80_step.cpp"
#include "../../src/machines/konami/konami_sound.cpp"
#include "../../src/machines/galaxianboard/galaxian_board.cpp"
#include "../../src/machines/galaxianboard/galaxian_stars.cpp"
#include "../../src/machines/scramble/scramble.cpp"
#include "../../src/machines/turtles/turtles.cpp"
#undef private
#undef protected
#endif

void setUp(void) {}
void tearDown(void) {}

#ifdef HAVE_ROM
unsigned int Input::buttons_get(void) { return 0; }
bool Input::demoSoundsOff(void) { return false; }

static machineBase *machine;
static Input input;
static unsigned short frame_buffer[240 * 8];
static sprite_S sprites[128];
static unsigned char memory[RAMSIZE];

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

static const uint16_t SOUND_LATCH = 0xb800;
static const uint16_t SOUND_TRIGGER = 0xb810;
static const uint8_t TRIGGER_IRQ = 0x08;
static const int CHUNKS_PER_FRAME = 6;
static const int AY_REGS = 32;

struct Changes {
  int total;
  int inside;  // in a slice after the first of its audio chunk
};

// Register changes the audio side plays after sound command `cmd`, and how
// many of them fall inside a chunk instead of on its first slice.
static Changes register_changes(int cmd, int frames) {
  static bool arena = false;
  if (!arena) {
    Arena::init();
    arena = true;
  }
  delete machine;
  Arena::reset();  // as the menu does between games
  turtles *m = new turtles();
  machine = m;
  m->init(&input, frame_buffer, sprites, memory);
  m->reset();
  m->start();
  m->start();

  Changes changes = {0, 0};
  uint8_t regs[AY_REGS] = {};
  uint8_t prev[AY_REGS] = {};
  int16_t out[AUDIO_CHUNK];
  const auto apply = [&](uint8_t reg, uint8_t value) { regs[reg] = value; };
  for (int f = 0; f < frames; f++) {
    if (f == 20) {
      m->selectCpu(0, m->maps[0]);
      m->wrZ80(SOUND_LATCH, cmd);
      m->wrZ80(SOUND_TRIGGER, 0);
      m->wrZ80(SOUND_TRIGGER, TRIGGER_IRQ);
    }
    m->run_frame();
    for (int c = 0; c < CHUNKS_PER_FRAME; c++) {
      int slice = 0;
      m->sound.log.play(out, AUDIO_CHUNK, apply, [&](int16_t *, int) {
        for (int r = 0; r < AY_REGS; r++) {
          if (regs[r] != prev[r]) {
            changes.total++;
            changes.inside += slice > 0;
          }
          prev[r] = regs[r];
        }
        slice++;
      });
    }
  }
  return changes;
}

// Sound 0x28 writes about 100 AY register changes in 100 frames. The log
// replays each in the 8-sample slice it happened in: most fall inside an
// audio chunk. Without frame markers all of a chunk's changes land on its
// first slice, as with one register snapshot per chunk.
static void test_writes_play_in_their_slice(void) {
  const Changes c = register_changes(0x28, 120);
  TEST_ASSERT_GREATER_THAN(50, c.total);
  TEST_ASSERT_GREATER_THAN(c.total / 2, c.inside);
}
#endif

int main(void) {
  UNITY_BEGIN();
#ifdef HAVE_ROM
  RUN_TEST(test_writes_play_in_their_slice);
#endif
  return UNITY_END();
}
