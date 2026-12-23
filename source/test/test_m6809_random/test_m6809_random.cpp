// Random programs with interrupts through the 6809 core: registers, flags,
// cycles and every bus access in order hash to the values recorded with the
// core before its 2026-12-23 rework, one switch case per opcode. All 256
// opcodes and both prefix pages occur.
#include <stdio.h>
#include <string.h>
#include <unity.h>

#include "../../src/cpus/m6809/m6809.c"

static uint8_t mem[0x10000];
static uint32_t hash;

// FNV-1a over 32 bit words
static void add(uint32_t v) { hash = (hash ^ v) * 16777619u; }

static uint8_t bus(m6809_state *s, uint16_t a, uint8_t v, uint8_t kind) {
  add(a | v << 16 | kind << 24);
  add(s->A | s->B << 8 | s->CC << 16);
  return v;
}

enum { BUS_READ, BUS_WRITE, BUS_OPCODE };

uint8_t m6809_read(m6809_state *s, uint16_t a) { return bus(s, a, mem[a], BUS_READ); }
uint8_t m6809_read_opcode(m6809_state *s, uint16_t a) { return bus(s, a, mem[a], BUS_OPCODE); }
void m6809_write(m6809_state *s, uint16_t a, uint8_t v) { mem[a] = bus(s, a, v, BUS_WRITE); }

static uint32_t rnd_state;
static uint32_t rnd() {
  rnd_state ^= rnd_state << 13;
  rnd_state ^= rnd_state >> 17;
  rnd_state ^= rnd_state << 5;
  return rnd_state;
}

static m6809_state cpu;

static void randomize() {
  cpu.A = rnd() >> 8;
  cpu.B = rnd() >> 8;
  cpu.CC = rnd() >> 8;
  cpu.DP = rnd() >> 8;
  cpu.X = rnd() >> 8;
  cpu.Y = rnd() >> 8;
  cpu.U = rnd() >> 8;
  cpu.S = rnd() >> 8;
  cpu.PC = rnd() >> 8;
  cpu.halted = 0;
}

static const int PROGRAMS = 400, RESTARTS = 100, STEPS = 24;

static uint32_t run(const MemPages *map, bool konami1, bool dummy_reads) {
  hash = 2166136261u;
  rnd_state = 0x2545f491;
  for (int p = 0; p < PROGRAMS; p++) {
    if (p % 50 == 0) {
      for (uint32_t i = 0; i < sizeof(mem); i++) {
        mem[i] = rnd() >> 7;
      }
    }
    m6809_reset_map(&cpu, map);
    cpu.konami1 = konami1;
    cpu.dummy_reads = dummy_reads;

    for (int i = 0; i < RESTARTS * STEPS; i++) {
      if (i % STEPS == 0) {
        randomize();
      }
      const uint32_t event = rnd() % 64;
      if (event == 0) {
        m6809_irq(&cpu);
      } else if (event == 1) {
        m6809_nmi(&cpu);
      } else if (event == 2) {
        m6809_firq(&cpu);
      }

      add(m6809_step(&cpu, event == 3 ? 3 : 1));
      add(cpu.A | cpu.B << 8 | cpu.CC << 16 | cpu.DP << 24);
      add(cpu.X | cpu.Y << 16);
      add(cpu.U | cpu.S << 16);
      add(cpu.PC | cpu.halted << 16 | cpu.nmi_armed << 24);
    }
  }
  for (uint32_t i = 0; i < sizeof(mem); i++) {
    add(mem[i]);
  }
  add(cpu.total_cycles);
  return hash;
}

void setUp(void) {}
void tearDown(void) {}

// every access through the callbacks
static void test_unmapped() {
  TEST_ASSERT_EQUAL_HEX32(0x3a1b3fd3, run(&m6809_no_map, false, false));
  TEST_ASSERT_EQUAL_HEX32(0xcecc1c9b, run(&m6809_no_map, false, true));
}

// every other page mapped: words cross between a page and a callback
static void test_half_mapped() {
  static MemPages map;
  for (int page = 0; page < (int)MEM_PAGES; page += 2) {
    map.read[page] = map.fetch[page] = map.write[page] = mem + (page << MEM_PAGE_SHIFT);
  }
  TEST_ASSERT_EQUAL_HEX32(0xd0d9b118, run(&map, false, false));
  TEST_ASSERT_EQUAL_HEX32(0xb6c9b753, run(&map, true, false));
}

int main(int, char **) {
  UNITY_BEGIN();
  RUN_TEST(test_unmapped);
  RUN_TEST(test_half_mapped);
  return UNITY_END();
}
