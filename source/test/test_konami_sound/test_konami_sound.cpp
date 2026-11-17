#include <stdio.h>
#include <unity.h>

// KonamiSound on its own: AY decode, latch, timer, IRQ edge. The sound
// Z80 runs from `program`, 64 KB of NOPs unless a test writes code.
#include <stdlib.h>
#include <string.h>
#define ENABLE_SCRAMBLE
#include "../../src/cpus/z80/Z80.c"
#include "../../src/emulation/ay8910.cpp"
#define Z80_TABLES_INCLUDED
#include "../../src/emulation/z80_step.cpp"
#include "../../src/machines/konami/konami_sound.cpp"

static uint8_t program[0x10000];

extern "C" {
unsigned char OpZ80_INL(unsigned short a) { return program[a]; }
unsigned char OpPrefixZ80_INL(unsigned short a) { return program[a]; }
unsigned char RdZ80(unsigned short a) { return program[a]; }
void WrZ80(unsigned short a, unsigned char v) { program[a] = v; }
unsigned char InZ80(unsigned short) { return 0x00; }
void OutZ80(unsigned short, unsigned char) {}
void PatchZ80(Z80 *) {}
word LoopZ80(Z80 *) { return INT_NONE; }
}

void setUp(void) { memset(program, 0, sizeof(program)); }
void tearDown(void) {}

// scramble: AY 0 at I/O 0x10 / 0x20, AY 1 (latch, timer) at 0x40 / 0x80
static const KonamiSound::Layout SCRAMBLE = {
  KonamiSound::BUS_IO, 2, 1, {{0x10, 0x20}, {0x40, 0x80}},
  0x8000, 0x1000, 0x8fff, 0x9000, 0x9fff, KonamiSound::IRQ_RISING,
  KonamiSound::TIMER_GALAXIAN, 8, 7
};

// time pilot: AY 0 (latch, timer) data at 0x4000, address at 0x5000
static const KonamiSound::Layout TIMEPLT = {
  KonamiSound::BUS_MEMORY, 2, 0, {{0x00, 0x00}, {0x00, 0x00}},
  0x3000, 0x0400, 0x3fff, 0x0000, 0x0000, KonamiSound::IRQ_RISING,
  KonamiSound::TIMER_TIMEPLT, 9, 5
};

static const uint8_t AY0_ADDR = 0x10, AY0_DATA = 0x20, AY1_ADDR = 0x40, AY1_DATA = 0x80;
static const uint8_t TONE_FINE = 0, MIXER = 7, PORT_A = 14, PORT_B = 15;

// Each AY has its own address latch: selecting a register on AY 1 leaves
// the one selected on AY 0 (hardware: BC1 / BDIR per chip).
static void test_address_latch_per_chip(void) {
  KonamiSound sound(SCRAMBLE);
  sound.out(AY0_ADDR, MIXER);
  sound.out(AY1_ADDR, PORT_A);
  sound.out(AY0_DATA, 0x38);
  sound.latch(0x5a);

  TEST_ASSERT_EQUAL_HEX8(0x38, sound.in(AY0_DATA));
  TEST_ASSERT_EQUAL_HEX8(0x5a, sound.in(AY1_DATA));

  sound.out(AY1_ADDR, TONE_FINE);
  sound.out(AY1_DATA, 0x11);
  TEST_ASSERT_EQUAL_HEX8(0x38, sound.in(AY0_DATA));
  TEST_ASSERT_EQUAL_HEX8(0x11, sound.in(AY1_DATA));
}

static void writeAy0(KonamiSound &sound, uint8_t reg, uint8_t v) {
  static const uint16_t AY0_ADDR_W = 0x5000, AY0_DATA_W = 0x4000;
  sound.wr(AY0_ADDR_W, reg);
  sound.wr(AY0_DATA_W, v);
}

static int32_t level(const int16_t *out, int n) {
  int32_t sum = 0;
  for (int i = 0; i < n; i++) {
    sum += abs(out[i]);
  }
  return sum;
}

// A tone switched off in the middle of a frame is heard in the frame's
// first half: the audio side plays each write at its time in the frame,
// not the registers as they are when it renders.
static void test_writes_play_at_their_time(void) {
  static const int PASSES = 100;
  static const uint8_t VOLUME_A = 8, TONES_ON = 0x3e, PERIOD = 0x40, LOUD = 15;
  static uint8_t rom[0x1000], ram[0x400];

  KonamiSound sound(TIMEPLT);
  sound.attach(rom, sizeof(rom), ram);
  Z80 z = {};
  ResetZ80(&z);

  sound.beginFrame(PASSES);
  writeAy0(sound, MIXER, TONES_ON);
  writeAy0(sound, TONE_FINE, PERIOD);
  writeAy0(sound, VOLUME_A, LOUD);
  for (int pass = 0; pass < PASSES; pass++) {
    if (pass == PASSES / 2) {
      writeAy0(sound, VOLUME_A, 0);
    }
    sound.run(z);
  }
  sound.endFrame();

  int16_t first[AUDIO_CHUNK], last[AUDIO_CHUNK];
  sound.render(first, AUDIO_CHUNK);
  for (int c = 1; c < 6; c++) {
    sound.render(last, AUDIO_CHUNK);
  }
  TEST_ASSERT_GREATER_THAN(0, level(first, AUDIO_CHUNK));
  TEST_ASSERT_EQUAL(0, level(last, AUDIO_CHUNK));
}

// One frame with a loud square tone on AY 0 voice A, an optional filter
// select write, rendered in AUDIO_CHUNK pieces.
static const uint16_t NO_SELECT = 0xffff;
static void scrambleTone(uint16_t select, int16_t (&out)[6][AUDIO_CHUNK]) {
  static const uint8_t VOLUME_A = 8, TONE_A_ONLY = 0x3e, PERIOD = 0x10, LOUD = 15;
  static const uint16_t FILTER_SELECT = 0x9000;

  KonamiSound sound(SCRAMBLE);
  sound.beginFrame(1);
  sound.out(AY0_ADDR, MIXER);
  sound.out(AY0_DATA, TONE_A_ONLY);
  sound.out(AY0_ADDR, TONE_FINE);
  sound.out(AY0_DATA, PERIOD);
  sound.out(AY0_ADDR, VOLUME_A);
  sound.out(AY0_DATA, LOUD);
  if (select != NO_SELECT) {
    sound.wr(FILTER_SELECT + select, 0);
  }
  sound.endFrame();
  for (int c = 0; c < 6; c++) {
    sound.render(out[c], AUDIO_CHUNK);
  }
}

// The select bits drive the CD4066 gates of the RC filters: a set bit
// switches its capacitor in (MAME konami netlist). Select 0 leaves every
// voice unfiltered, bit 0 puts 0.22 uF on AY 0 voice A.
static void test_filter_select_bit_switches_capacitor_in(void) {
  static int16_t plain[6][AUDIO_CHUNK], zero[6][AUDIO_CHUNK], cap[6][AUDIO_CHUNK];
  scrambleTone(NO_SELECT, plain);
  scrambleTone(0x000, zero);
  scrambleTone(0x001, cap);

  TEST_ASSERT_EQUAL_INT16_ARRAY(plain[0], zero[0], 6 * AUDIO_CHUNK);
  TEST_ASSERT_TRUE(memcmp(plain, cap, sizeof(plain)) != 0);
}

// Changes of port B (timer) seen once per run() over one second of frames,
// the sound Z80 executing NOPs.
template <typename Read>
static int timerChanges(KonamiSound &sound, int passes, Read read) {
  static const int FRAMES_PER_SECOND = 60;
  Z80 z = {};
  ResetZ80(&z);
  int changes = 0;
  uint8_t last = read();
  for (int f = 0; f < FRAMES_PER_SECOND; f++) {
    sound.beginFrame(passes);
    for (int p = 0; p < passes; p++) {
      sound.run(z);
      const uint8_t v = read();
      changes += v != last;
      last = v;
    }
    sound.endFrame();
  }
  return changes;
}

// The LS90 timer counts sound CPU cycles (MAME timeplt_audio portB_r:
// total_cycles / 512): one second steps it 1789772 / 512 = 3496 times.
static void test_timeplt_timer_counts_cycles(void) {
  static const uint16_t AY0_ADDR_W = 0x5000, AY0_DATA_R = 0x4000;
  KonamiSound sound(TIMEPLT);
  sound.wr(AY0_ADDR_W, PORT_B);
  const int changes = timerChanges(sound, 1280, [&]() { return sound.rd(AY0_DATA_R); });
  TEST_ASSERT_INT_WITHIN(3, 3496, changes);
}

// The scramble board computes port B from the cycle count (MAME
// konami_sound_timer_r): low bits 0x0e, a new value every 256 sound
// cycles, 1789772 / 256 = 6991 per second.
static void test_galaxian_timer_counts_cycles(void) {
  KonamiSound sound(SCRAMBLE);
  sound.out(AY1_ADDR, PORT_B);
  TEST_ASSERT_EQUAL_HEX8(0x0e, sound.in(AY1_DATA));
  const int changes = timerChanges(sound, 1250, [&]() { return sound.in(AY1_DATA); });
  TEST_ASSERT_INT_WITHIN(3, 6991, changes);
}

// A Z80 takes an IRQ only after the instruction that follows EI: an ISR
// ending in EI; RET returns before the next IRQ. A pending IRQ before
// `EI; NOP` pushes the address after the NOP.
static void test_irq_waits_one_instruction_after_ei(void) {
  static const uint8_t OP_EI = 0xfb;
  static uint8_t rom[0x1000], ram[0x400];

  program[0x0000] = OP_EI;
  KonamiSound sound(SCRAMBLE);
  sound.attach(rom, sizeof(rom), ram);
  Z80 z = {};
  ResetZ80(&z);
  const uint16_t sp = z.SP.W;

  sound.irq(1);
  sound.beginFrame(1);
  sound.run(z);
  sound.endFrame();

  const uint16_t pushed = program[sp - 2] | (program[sp - 1] << 8);
  TEST_ASSERT_EQUAL_HEX16(0x0002, pushed);
}

int main(void) {
  UNITY_BEGIN();
  RUN_TEST(test_irq_waits_one_instruction_after_ei);
  RUN_TEST(test_address_latch_per_chip);
  RUN_TEST(test_writes_play_at_their_time);
  RUN_TEST(test_filter_select_bit_switches_capacitor_in);
  RUN_TEST(test_timeplt_timer_counts_cycles);
  RUN_TEST(test_galaxian_timer_counts_cycles);
  return UNITY_END();
}
