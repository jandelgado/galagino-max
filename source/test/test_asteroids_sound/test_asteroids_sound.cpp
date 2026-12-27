#include <stdio.h>
#include <string.h>
#include <unity.h>

// Asteroids discrete sound: every voice renders the samples it always did.
#include "../../src/emulation/discrete.cpp"
#define GAME_ASTEROIDS
#include "../../src/machines/asteroids/asteroids_sound.cpp"

void setUp(void) {}
void tearDown(void) {}

static uint32_t hash(uint32_t h, const int16_t *p, int n) {
  for (int i = 0; i < n; i++) {
    h = (h ^ (uint16_t)p[i]) * 16777619u;
  }
  return h;
}

// each latch bit, thump and explosion register value alone, then together
static void test_voices(void) {
  AsteroidsSound sound;
  uint8_t regs[4] = {};
  int16_t out[64];
  uint32_t h = 2166136261u;
  int loud = 0;
  for (int step = 0; step < 1024; step++) {
    const uint8_t v = step;
    memset(regs, 0, sizeof(regs));
    switch (step >> 8) {
      case 0: regs[AST_SND_LATCH] = 1 << (v >> 5); break;
      case 1: regs[AST_SND_THUMP] = v & 0x1f; break;
      case 2: regs[AST_SND_EXPLODE] = v; break;
      default: regs[AST_SND_LATCH] = v; regs[AST_SND_THUMP] = v >> 3; regs[AST_SND_EXPLODE] = v * 7; break;
    }
    regs[AST_SND_NOISE_RESET] = step >> 7;
    for (int k = 0; k < 6; k++) {
      sound.render(regs, out, 64);
      h = hash(h, out, 64);
      loud += out[63] != 0;
    }
  }
  printf("asteroids sound hash 0x%08x\n", h);
  TEST_ASSERT_GREATER_THAN(1000, loud);
  TEST_ASSERT_EQUAL_HEX32(0xae8fa227, h);
}

int main(int, char **) {
  UNITY_BEGIN();
  RUN_TEST(test_voices);
  return UNITY_END();
}
