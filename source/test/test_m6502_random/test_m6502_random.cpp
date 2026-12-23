// Random programs with interrupts through the 6502 core: registers, flags,
// cycles and every bus access in order (words low byte first) hash to the values recorded with the
// core before its 2026-12-23 rework, one switch case per opcode. All 256
// opcodes occur.
#include <stdio.h>
#include <string.h>
#include <unity.h>

#include "../../src/cpus/m6502/m6502.c"

static uint8_t mem[0x10000];
static uint32_t hash;

// FNV-1a over 32 bit words
static void add(uint32_t v) { hash = (hash ^ v) * 16777619u; }

enum { BUS_READ, BUS_WRITE, BUS_OPCODE };

static uint8_t bus(const m6502_t *c, uint16_t a, uint8_t v, uint8_t kind) {
  add(a | v << 16 | kind << 24);
  add(c->a | c->x << 8 | c->y << 16 | (uint32_t)c->sp << 24);
  return v;
}

static uint8_t rd(m6502_t *c, uint16_t a) { return bus(c, a, mem[a], BUS_READ); }
static uint8_t rd_opcode(m6502_t *c, uint16_t a) { return bus(c, a, mem[a] ^ 0x44, BUS_OPCODE); }
static void wr(m6502_t *c, uint16_t a, uint8_t v) { mem[a] = bus(c, a, v, BUS_WRITE); }

static uint32_t rnd_state;
static uint32_t rnd() {
  rnd_state ^= rnd_state << 13;
  rnd_state ^= rnd_state >> 17;
  rnd_state ^= rnd_state << 5;
  return rnd_state;
}

static m6502_t cpu;

static void randomize() {
  cpu.a = rnd() >> 8;
  cpu.x = rnd() >> 8;
  cpu.y = rnd() >> 8;
  cpu.sp = rnd() >> 8;
  cpu.p = ((rnd() >> 8) | M6502_FU) & ~M6502_FB;  // as after PLP
  cpu.pc = rnd() >> 8;
}

enum class Opcodes { PLAIN, HOOK };
enum class Decimal { ON, OFF };

static const int PROGRAMS = 400, RESTARTS = 100, STEPS = 24;

static uint32_t run(const MemPages *map, Opcodes opcodes, Decimal decimal) {
  hash = 2166136261u;
  rnd_state = 0x2545f491;
  memset(&cpu, 0, sizeof(cpu));
  cpu.read = rd;
  cpu.write = wr;
  cpu.fetch = opcodes == Opcodes::HOOK ? rd_opcode : nullptr;
  cpu.map = map;
  cpu.decimal_disabled = decimal == Decimal::OFF;

  for (int p = 0; p < PROGRAMS; p++) {
    if (p % 50 == 0) {
      for (uint32_t i = 0; i < sizeof(mem); i++) {
        mem[i] = rnd() >> 7;
      }
    }
    m6502_reset(&cpu);

    for (int i = 0; i < RESTARTS * STEPS; i++) {
      if (i % STEPS == 0) {
        randomize();
      }
      const uint32_t event = rnd() % 64;
      cpu.irq = event < 4;
      cpu.nmi = event == 4;

      add(m6502_step(&cpu));
      add(cpu.a | cpu.x << 8 | cpu.y << 16 | (uint32_t)cpu.sp << 24);
      add(cpu.pc | cpu.p << 16 | (uint32_t)cpu.nmi << 24);
    }
  }
  for (uint32_t i = 0; i < sizeof(mem); i++) {
    add(mem[i]);
  }
  return hash;
}

void setUp(void) {}
void tearDown(void) {}

// every access through the hooks
static void test_unmapped() {
  TEST_ASSERT_EQUAL_HEX32(0xdba4bf1a, run(&m6502_no_map, Opcodes::PLAIN, Decimal::ON));
  TEST_ASSERT_EQUAL_HEX32(0xd2b3fb25, run(&m6502_no_map, Opcodes::HOOK, Decimal::ON));
}

// every other page mapped: words cross between a page and a hook
static void test_half_mapped() {
  static MemPages map;
  for (int page = 0; page < (int)MEM_PAGES; page += 2) {
    map.read[page] = map.fetch[page] = map.write[page] = mem + (page << MEM_PAGE_SHIFT);
  }
  TEST_ASSERT_EQUAL_HEX32(0x11731e1d, run(&map, Opcodes::PLAIN, Decimal::ON));
  TEST_ASSERT_EQUAL_HEX32(0x2d4eb2a2, run(&map, Opcodes::PLAIN, Decimal::OFF));
}

int main(int, char **) {
  UNITY_BEGIN();
  RUN_TEST(test_unmapped);
  RUN_TEST(test_half_mapped);
  return UNITY_END();
}
