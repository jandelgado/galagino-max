#include <stdio.h>
#include <unity.h>

// KonamiSound on its own: AY decode, latch, timer, IRQ edge. The sound
// Z80 runs from `program`, 64 KB of NOPs unless a test writes code.
#include <stddef.h>
#include <stdlib.h>
#include <string.h>
#define ENABLE_SCRAMBLE
#include "../../src/cpus/z80/Z80.c"
#include "../../src/emulation/ay8910.cpp"
#define Z80_TABLES_INCLUDED
#include "../../src/emulation/z80_step.cpp"
#include "../../src/machines/konami/konami_sound.cpp"

static uint8_t program[0x10000];
static KonamiSound *bus = nullptr;  // I/O decode, when a test sets it
static uint16_t countedPc[KonamiSound::MAX_IDLE];       // opcode fetches counted at these
static uint32_t counted = 0;

extern "C" {
unsigned char OpZ80_INL(unsigned short a) {
  for (uint16_t pc : countedPc) {
    counted += pc && a == pc;
  }
  return program[a];
}
unsigned char OpPrefixZ80_INL(unsigned short a) { return program[a]; }
unsigned char RdZ80(unsigned short a) { return program[a]; }
void WrZ80(unsigned short a, unsigned char v) { program[a] = v; }
unsigned char InZ80(unsigned short p) { return bus ? bus->in(p & 0xff) : 0x00; }
void OutZ80(unsigned short p, unsigned char v) {
  if (bus) {
    bus->out(p & 0xff, v);
  }
}
void PatchZ80(Z80 *) {}
word LoopZ80(Z80 *) { return INT_NONE; }
}

void setUp(void) {
  memset(program, 0, sizeof(program));
  memset(countedPc, 0, sizeof(countedPc));
  bus = nullptr;
}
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

// A scramble style sound program: two loops wait for the timer tick (port
// B bit 7 set, then clear), each tick writes AY 0 volume A; every 4th tick
// waits in a third loop for the IRQ handler to set the word at 0x8101 from
// the latch. The handler also writes AY 0 (volume B).
static const uint16_t WAIT_SET = 0x0104, WAIT_CLEAR = 0x010e, WAIT_FLAG = 0x0132;
static void loadIdleProgram(void) {
  static const uint8_t IRQ[] = {
    0xf5,              // 0038 push af
    0x3e, 0x0e,        //      ld a,0e
    0xd3, 0x40,        //      out (40),a
    0xdb, 0x80,        //      in a,(80)     latch
    0x32, 0x01, 0x81,  //      ld (8101),a
    0x3e, 0x09,        //      ld a,09
    0xd3, 0x10,        //      out (10),a
    0x3a, 0x01, 0x81,  //      ld a,(8101)
    0xe6, 0x0f,        //      and 0f
    0xd3, 0x20,        //      out (20),a
    0x3e, 0x0f,        //      ld a,0f
    0xd3, 0x40,        //      out (40),a
    0xf1,              //      pop af
    0xfb,              //      ei
    0xc9,              //      ret
  };
  static const uint8_t MAIN[] = {
    0x31, 0x00, 0x84,        // 0100 ld sp,8400
    0xfb,                    //      ei
    0x3e, 0x0f,              // 0104 ld a,0f       WAIT_SET
    0xd3, 0x40,              //      out (40),a
    0xdb, 0x80,              //      in a,(80)
    0xe6, 0x80,              //      and 80
    0x20, 0xf6,              //      jr nz,0104
    0x3e, 0x0f,              // 010e ld a,0f       WAIT_CLEAR
    0xd3, 0x40,              //      out (40),a
    0xdb, 0x80,              //      in a,(80)
    0xe6, 0x80,              //      and 80
    0x28, 0xf6,              //      jr z,010e
    0xf3,                    //      di
    0x21, 0x00, 0x80,        //      ld hl,8000
    0x34,                    //      inc (hl)      ticks
    0x3e, 0x08,              //      ld a,08
    0xd3, 0x10,              //      out (10),a
    0x7e,                    //      ld a,(hl)
    0xe6, 0x0f,              //      and 0f
    0xd3, 0x20,              //      out (20),a
    0x7e,                    //      ld a,(hl)
    0xe6, 0x03,              //      and 03
    0xfb,                    //      ei
    0x20, 0xd8,              //      jr nz,0104
    0x21, 0x00, 0x00,        //      ld hl,0000
    0x22, 0x01, 0x81,        //      ld (8101),hl
    0xed, 0x4b, 0x01, 0x81,  // 0132 ld bc,(8101)  WAIT_FLAG
    0x78,                    //      ld a,b
    0xb1,                    //      or c
    0xc2, 0x04, 0x01,        //      jp nz,0104
    0x18, 0xf5,              //      jr 0132
  };
  static const uint8_t JP_MAIN[] = {0xc3, 0x00, 0x01};
  memset(program, 0, sizeof(program));
  memcpy(program, JP_MAIN, sizeof(JP_MAIN));
  memcpy(program + 0x38, IRQ, sizeof(IRQ));
  memcpy(program + 0x100, MAIN, sizeof(MAIN));
}

// FNV-1a
static uint32_t hash(uint32_t h, const void *p, uint32_t n) {
  const uint8_t *b = (const uint8_t *)p;
  for (uint32_t i = 0; i < n; i++) {
    h = (h ^ b[i]) * 16777619u;
  }
  return h;
}

// Runs the program for `frames` frames with an IRQ (latch value first)
// per frame; per frame a hash of CPU registers, RAM and the audio out.
static const int IDLE_FRAMES = 120;
static void runIdleProgram(const KonamiSound::IdleLoops &loops, uint32_t (&hashes)[IDLE_FRAMES]) {
  static const int PASSES = 1250;
  static const uint16_t RAM = 0x8000, RAM_SIZE = 0x400;

  loadIdleProgram();
  KonamiSound sound(SCRAMBLE, loops);
  sound.attach(program, 0x200, program + RAM);
  bus = &sound;
  Z80 z = {};
  ResetZ80(&z);
  sound.reset();

  for (int f = 0; f < IDLE_FRAMES; f++) {
    const int irqAt = (f * 37) % PASSES;
    sound.beginFrame(PASSES);
    for (int p = 0; p < PASSES; p++) {
      if (p == irqAt) {
        sound.latch(1 + f % 200);
        sound.irq(1);
      }
      if (p == irqAt + 5) {
        sound.irq(0);
      }
      sound.run(z);
    }
    sound.endFrame();

    int16_t out[6 * AUDIO_CHUNK];
    for (int c = 0; c < 6; c++) {
      sound.render(out + c * AUDIO_CHUNK, AUDIO_CHUNK);
    }
    uint32_t h = hash(2166136261u, &z, offsetof(Z80, R) + 1);
    h = hash(h, program + RAM, RAM_SIZE);
    hashes[f] = hash(h, out, sizeof(out));
  }
  bus = nullptr;
}

// opcode fetches at the heads of `count` while running with `loops`
static uint32_t headFetches(const KonamiSound::IdleLoops &loops, const KonamiSound::IdleLoops &count,
                            uint32_t (&hashes)[IDLE_FRAMES]) {
  for (int i = 0; i < KonamiSound::MAX_IDLE; i++) {
    countedPc[i] = count[i].pc;
  }
  counted = 0;
  runIdleProgram(loops, hashes);
  return counted;
}

// Parked in its wait loops, the CPU ends every frame in the state plain
// stepping gives: registers, RAM (stack included) and AY writes at their
// time, IRQs taken at the same instruction. It runs a fraction of the
// loop passes.
static void test_idle_loops_skip_exactly(void) {
  static const KonamiSound::IdleLoops LOOPS = {
    {WAIT_SET, 48, 18, 0x80, KonamiSound::STAY_SET, 0},
    {WAIT_CLEAR, 48, 18, 0x80, KonamiSound::STAY_CLEAR, 0},
  };
  static const KonamiSound::IdleLoops FLAG_LOOP = {
    {WAIT_FLAG, 50, 0, 0, KonamiSound::STAY_ZERO, 0x8101},
  };
  static uint32_t plain[IDLE_FRAMES], timer[IDLE_FRAMES], flag[IDLE_FRAMES];

  const uint32_t timerPlain = headFetches(KonamiSound::NO_IDLE, LOOPS, plain);
  const uint32_t timerParked = headFetches(LOOPS, LOOPS, timer);
  const uint32_t flagPlain = headFetches(KonamiSound::NO_IDLE, FLAG_LOOP, plain);
  const uint32_t flagParked = headFetches(FLAG_LOOP, FLAG_LOOP, flag);

  TEST_ASSERT_EQUAL_HEX32_ARRAY(plain, timer, IDLE_FRAMES);
  TEST_ASSERT_EQUAL_HEX32_ARRAY(plain, flag, IDLE_FRAMES);
  TEST_ASSERT_LESS_THAN(timerPlain / 10, timerParked);
  TEST_ASSERT_LESS_THAN(flagPlain / 10, flagParked);
}

int main(void) {
  UNITY_BEGIN();
  RUN_TEST(test_irq_waits_one_instruction_after_ei);
  RUN_TEST(test_address_latch_per_chip);
  RUN_TEST(test_writes_play_at_their_time);
  RUN_TEST(test_filter_select_bit_switches_capacitor_in);
  RUN_TEST(test_timeplt_timer_counts_cycles);
  RUN_TEST(test_galaxian_timer_counts_cycles);
  RUN_TEST(test_idle_loops_skip_exactly);
  return UNITY_END();
}
