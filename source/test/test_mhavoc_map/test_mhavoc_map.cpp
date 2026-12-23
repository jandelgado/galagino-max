#include <stddef.h>
#include <stdio.h>
#include <string.h>
#include <unity.h>

// Major Havoc with its plain RAM and ROM served by the 6502 memory maps
// (alpha and gamma): the game must do exactly what it did with its own
// address compare chains. Both CPUs, all machine RAM (banks, VRAM, gamma
// RAM, EEPROM), POKEY registers and the latch / page state hash to the
// values recorded with the old handlers, in attract and with coin, start,
// stick and fire input. ROM headers come from romconv; without them the
// tests are skipped.
#if __has_include("../../src/machines/mhavoc/mhavoc_rom.h")
#define HAVE_ROM 1
#define GAME_MHAVOC
#include "../../src/emulation/lzma/LzmaDec.c"
#include "../../src/emulation/arena.cpp"
#include "../../src/cpus/m6502/m6502.c"
#include "../../src/emulation/vector2d.cpp"
#include "../../src/emulation/avg.cpp"
#include "../../src/emulation/dvg.cpp"
#include "../../src/emulation/pokey.cpp"
#include "../../src/machines/bwidow/bwidow_layout.cpp"
#define private public
#define protected public
#include "../../src/machines/dvgMachine.cpp"
#include "../../src/machines/mhavoc/mhavoc_layout.cpp"
#include "../../src/machines/mhavoc/mhavoc.cpp"
#undef private
#undef protected
#endif

void setUp(void) {}
void tearDown(void) {}

#ifdef HAVE_ROM
static unsigned int keys;
unsigned int Input::buttons_get(void) { return keys; }
bool Input::demoSoundsOff(void) { return false; }
extern "C" void ResetZ80(Z80 *) {}

static Input input;
static unsigned short frame_buffer[240 * 8];
static sprite_S sprites[128];
static unsigned char memory[RAMSIZE];
static mhavoc *machine;

static uint32_t hash(uint32_t h, const void *data, size_t n) {
  const uint8_t *p = (const uint8_t *)data;
  for (size_t i = 0; i < n; i++) {
    h = (h ^ p[i]) * 16777619u;
  }
  return h;
}

// registers up to the hooks (pc, a, x, y, sp, p), irq, nmi
static uint32_t hashCpu(uint32_t h, const m6502_t &cpu) {
  h = hash(h, &cpu, offsetof(m6502_t, read));
  return hash(h, &cpu.irq, 2);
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
  memset(memory, 0, sizeof(memory));
  machine = new mhavoc();
  machine->init(&input, frame_buffer, sprites, memory);
  machine->reset();
  machine->start();
  machine->start();
}

// alpha RAM in the order the hashes were recorded with: 0000-01ff,
// 0800-09ff, VRAM, bank 0 and bank 1 (0200-07ff each), the rest
static uint32_t hashMemory(uint32_t h) {
  const uint32_t VRAM_END = mhavoc::VRAM_OFS + dvgMachine::MAX_VRAM_SIZE;
  h = hash(h, memory, 0x200);
  h = hash(h, memory + mhavoc::RAM_HIGH_OFS, 0x200);
  h = hash(h, memory + mhavoc::VRAM_OFS, VRAM_END - mhavoc::VRAM_OFS);
  for (uint8_t bank = 0; bank < 2; bank++) {
    h = hash(h, memory + (bank == machine->ram_page ? mhavoc::BANK_LOW_OFS : mhavoc::BANK_SPARE_OFS),
             mhavoc::BANK_LOW_SIZE);
    h = hash(h, memory + mhavoc::BANK_OFS + bank * mhavoc::BANK_SIZE, mhavoc::BANK_SIZE);
  }
  return hash(h, memory + mhavoc::BETA_OFS, sizeof(memory) - mhavoc::BETA_OFS);
}

// CPUs, RAM, POKEY registers and latch / page state after `frames` frames;
// play starts games at frame ~500 and ~4700 (alpha 0x00ac credits)
static uint32_t run(int frames, bool play) {
  boot();
  uint32_t seed = 3;
  for (int f = 0; f < frames; f++) {
    keys = 0;
    if (play) {
      seed = seed * 1664525u + 1013904223u;
      static const unsigned int moves[4] = {BUTTON_LEFT, BUTTON_RIGHT, BUTTON_DOWN, 0};
      keys = f % 2400 >= 400 && f % 2400 < 406 ? BUTTON_COIN : 0;
      keys |= f % 2400 >= 500 && f % 2400 < 506 ? BUTTON_START : 0;
      keys |= f % 2400 > 600 ? moves[(seed >> 20) & 3] : 0;
      keys |= f % 2400 > 600 && ((seed >> 24) & 3) == 0 ? BUTTON_FIRE : 0;
    }
    machine->run_frame();
  }
  keys = 0;

  uint32_t h = hashCpu(2166136261u, machine->m_cpu);
  h = hashCpu(h, machine->gamma);
  h = hashMemory(h);
  h = hash(h, machine->soundregs, sizeof(machine->soundregs));
  const uint8_t state[] = {machine->alpha_data, machine->gamma_data, machine->alpha_rcvd,
                           machine->alpha_xmtd, machine->gamma_rcvd, machine->gamma_xmtd,
                           machine->player_1, machine->out0_value, machine->rom_page,
                           machine->ram_page, machine->gamma_held, machine->alpha_irq_clock,
                           machine->gamma_irq_clock, machine->alpha_irq_enable, machine->allpot};
  h = hash(h, state, sizeof(state));
  const uint32_t clocks[] = {machine->cycles, machine->gamma_cycles, uint32_t(machine->gamma_debt),
                             machine->next_tick, machine->avg_done_at};
  return hash(h, clocks, sizeof(clocks));
}

static uint32_t check(int frames, bool play, uint32_t expect) {
  const uint32_t h = run(frames, play);
  printf("mhavoc %d frames%s: hash 0x%08x\n", frames, play ? " play" : "", h);
  TEST_ASSERT_EQUAL_HEX32(expect, h);
  return h;
}

// Recorded with the native loops (ec3a, a0b7), 2026-12-23. Without them, or
// with a pass only where it fits the slice: 0x8679fa2f, 0x2e08936e,
// 0x7b69e3a5, as before the memory map.
static void test_mhavoc(void) {
  check(6000, false, 0x24bbbd13);
  const uint32_t attract = check(12000, false, 0x09d473a1);
  const uint32_t play = check(12000, true, 0x949a6138);
  TEST_ASSERT_NOT_EQUAL(attract, play);
}
#endif

int main(int, char **) {
  UNITY_BEGIN();
#ifdef HAVE_ROM
  RUN_TEST(test_mhavoc);
#endif
  return UNITY_END();
}
