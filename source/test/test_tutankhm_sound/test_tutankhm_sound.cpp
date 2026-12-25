#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unity.h>

#if __has_include("../../src/machines/tutankhm/tutankhm_rom.h")
#define HAVE_ROM 1
#define ENABLE_TUTANKHM
#include "../../src/emulation/lzma/LzmaDec.c"
#include "../../src/emulation/arena.cpp"
#include "../../src/cpus/m6809/m6809.c"
#include "../../src/cpus/z80/Z80.c"
#include "../../src/emulation/ay8910.cpp"
#define private public
#define protected public
#include "../../src/machines/mappedZ80.cpp"
#define Z80_TABLES_INCLUDED
#include "../../src/emulation/z80_step.cpp"
#include "../../src/machines/konami/konami_sound.cpp"
#include "../../src/machines/tutankhm/tutankhm.cpp"
#undef private
#undef protected
#endif

void setUp(void) {}
void tearDown(void) {}

#ifdef HAVE_ROM
unsigned int Input::buttons_get(void) { return 0; }
bool Input::demoSoundsOff(void) { return false; }

static tutankhm *machine;
static Input input;
static unsigned short frame_buffer[240 * 8];
static sprite_S sprites[128];
static unsigned char memory[RAMSIZE];

extern "C" {
unsigned char OpZ80_INL(unsigned short a) { return machine->opZ80(a); }
unsigned char OpPrefixZ80_INL(unsigned short a) { return machine->opZ80(a); }
unsigned char RdZ80(unsigned short a) { return machine->rdZ80(a); }
void WrZ80(unsigned short a, unsigned char v) { machine->wrZ80(a, v); }
unsigned char InZ80(unsigned short p) { return 0xff; }
void OutZ80(unsigned short p, unsigned char v) {}
void PatchZ80(Z80 *) {}
word LoopZ80(Z80 *) { return INT_NONE; }
}
unsigned char m6809_read(m6809_state *s, uint16_t a) { return machine->m6809_read(s, a); }
unsigned char m6809_read_opcode(m6809_state *s, uint16_t a) { return machine->m6809_read_opcode(s, a); }
void m6809_write(m6809_state *s, uint16_t a, uint8_t v) { machine->m6809_write(s, a, v); }

static const uint16_t SOUND_LATCH = 0x8700;
static const uint16_t SOUND_TRIGGER = 0x8600;
static const int CHUNKS_PER_FRAME = 6;
static const int AY1_VOLUME_A = 8;
static const int AY_REGS = 32;

static void boot(void) {
  static bool arena = false;
  if (!arena) {
    Arena::init();
    arena = true;
  }
  Arena::reset();  // as the menu does between games
  machine = new tutankhm();
  machine->init(&input, frame_buffer, sprites, memory);
  machine->reset();
  machine->start();
}

static void command(uint8_t cmd) {
  machine->m6809_write(&machine->main_cpu, SOUND_LATCH, cmd);
  machine->m6809_write(&machine->main_cpu, SOUND_TRIGGER, 0);
  machine->m6809_write(&machine->main_cpu, SOUND_TRIGGER, 1);
}

// Counts how often AY1 volume A changes between the register states the
// audio side renders. Sound 74 (Appear) drives that volume about once per
// millisecond as a software waveform (MAME: ~1300 writes in 0.8 s); one
// register snapshot per audio chunk sees at most 6 changes per frame.
static int volume_changes(int cmd, int frames) {
  boot();

  int changes = 0;
  int last = 0;
  uint8_t regs[AY_REGS] = {};
  int16_t out[AUDIO_CHUNK];
  const auto apply = [&](uint8_t reg, uint8_t value) { regs[reg] = value; };
  for (int f = 0; f < frames; f++) {
    if (f == 20) {
      command(cmd);
    }
    machine->run_frame();
    for (int c = 0; c < CHUNKS_PER_FRAME; c++) {
      machine->sound.log.play(out, AUDIO_CHUNK, apply, [&](int16_t *, int) {
        changes += regs[AY1_VOLUME_A] != last;
        last = regs[AY1_VOLUME_A];
      });
    }
  }
  delete machine;
  return changes;
}

static void test_appear_volume_waveform(void) {
  TEST_ASSERT_GREATER_THAN(400, volume_changes(74, 70));
}

// mean absolute output over 12 frames (0.2 s)
static int32_t level(void) {
  static const int FRAMES = 12;

  int32_t sum = 0;
  int16_t out[AUDIO_CHUNK];
  for (int c = 0; c < FRAMES * CHUNKS_PER_FRAME; c++) {
    if (c % CHUNKS_PER_FRAME == 0) {
      machine->run_frame();
    }
    machine->renderAudio(out, AUDIO_CHUNK);
    for (int i = 0; i < AUDIO_CHUNK; i++) {
      sum += abs(out[i]);
    }
  }
  return sum;
}

// Sound 9 (shot): one envelope fades over 2.3 s. On the chip's logarithmic
// volume it is nearly gone when the next shot falls; linear it drones on.
static void test_shot_fades(void) {
  static const uint8_t SHOT = 9;

  boot();
  for (int f = 0; f < 20; f++) {
    machine->run_frame();
  }
  command(SHOT);
  const int32_t start = level();
  for (int i = 0; i < 4; i++) {
    level();
  }
  TEST_ASSERT_GREATER_THAN(0, start);
  TEST_ASSERT_LESS_THAN(start / 4, level());  // 1.0 to 1.2 s
  delete machine;
}
#endif

int main(void) {
  UNITY_BEGIN();
#ifdef HAVE_ROM
  RUN_TEST(test_appear_volume_waveform);
  RUN_TEST(test_shot_fades);
#endif
  return UNITY_END();
}
