#include <stdio.h>
#include <string.h>
#include <unity.h>

// Bosconian sound: the 52xx speech through the sub CPU's 06xx and the
// machine's mix. ROM headers come from romconv (./convert.sh bosconian);
// without them the tests are skipped.
#if __has_include("../../src/machines/bosconian/bosconian_rom.h")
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

static Input input;
static unsigned short frame_buffer[256 * 8];
static sprite_S sprites[128];
static unsigned char memory[RAMSIZE];
static bosconian *machine;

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
}

// "Blast off": sample 1 of the 52xx ROM, bytes 0x0021-0x091a = 4602
// nibbles at 4 kHz (the 52xx program's timer: 2 ticks of 32 MCU cycles,
// MAME trace) = 27612 samples at 24 kHz
static void test_speech_length(void) {
  static const int EXPECT = 27612;
  boot();
  machine->wrZ80(0x9100, 0x82);   // 06xx_1: write mode, 52xx selected
  machine->wrZ80(0x9000, 0x01);
  machine->wrZ80(0x9100, 0x10);

  static int16_t out[AUDIO_CHUNK];
  int last = -1;
  for (int c = 0; c < 2 * EXPECT / AUDIO_CHUNK; c++) {
    machine->renderAudio(out, AUDIO_CHUNK);
    for (int i = 0; i < AUDIO_CHUNK; i++) {
      if (out[i]) {
        last = c * AUDIO_CHUNK + i;
      }
      TEST_ASSERT_TRUE(out[i] <= AUDIO_MAX && out[i] >= -AUDIO_MAX);
    }
  }
  TEST_ASSERT_INT_WITHIN(EXPECT / 50, EXPECT, last + 1);
}
#endif

int main(int, char **) {
  UNITY_BEGIN();
#ifdef HAVE_ROM
  RUN_TEST(test_speech_length);
#endif
  return UNITY_END();
}
