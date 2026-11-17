#include <stdio.h>
#include <unity.h>

// KonamiSound on its own: AY decode, latch, timer, IRQ edge.
#define ENABLE_SCRAMBLE
#include "../../src/cpus/z80/Z80.c"
#include "../../src/emulation/ay8910.cpp"
#include "../../src/machines/konami/konami_sound.cpp"

extern "C" {
unsigned char OpZ80_INL(unsigned short) { return 0x00; }
unsigned char OpPrefixZ80_INL(unsigned short) { return 0x00; }
unsigned char RdZ80(unsigned short) { return 0x00; }
void WrZ80(unsigned short, unsigned char) {}
unsigned char InZ80(unsigned short) { return 0x00; }
void OutZ80(unsigned short, unsigned char) {}
void PatchZ80(Z80 *) {}
word LoopZ80(Z80 *) { return INT_NONE; }
}

void setUp(void) {}
void tearDown(void) {}

// scramble: AY 0 at I/O 0x10 / 0x20, AY 1 (latch, timer) at 0x40 / 0x80
static const KonamiSound::Layout SCRAMBLE = {
  KonamiSound::BUS_IO, 2, 1, {{0x10, 0x20}, {0x40, 0x80}},
  0x8000, 0x1000, 0x8fff, 0x9000, KonamiSound::IRQ_RISING,
  KonamiSound::TIMER, 10, 40, 2, 1, 0, 8, 7
};

static const uint8_t AY0_ADDR = 0x10, AY0_DATA = 0x20, AY1_ADDR = 0x40, AY1_DATA = 0x80;
static const uint8_t TONE_FINE = 0, MIXER = 7, PORT_A = 14;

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

int main(void) {
  UNITY_BEGIN();
  RUN_TEST(test_address_latch_per_chip);
  return UNITY_END();
}
