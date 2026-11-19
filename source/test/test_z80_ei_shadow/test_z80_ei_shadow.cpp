// EI shadow as a real Z80 and MAME (z80.cpp after_ei): EI sets IFF1 and IFF2
// at once, but no maskable IRQ is taken before the next instruction ran.
// NMI is not blocked.
#include <string.h>
#include <unity.h>

#include "../../src/cpus/z80/Z80.c"
#define Z80_TABLES_INCLUDED
#include "../../src/emulation/z80_step.cpp"

static uint8_t mem[0x10000];

extern "C" {
unsigned char OpZ80_INL(unsigned short a) { return mem[a]; }
unsigned char OpPrefixZ80_INL(unsigned short a) { return mem[a]; }
unsigned char RdZ80(unsigned short a) { return mem[a]; }
void WrZ80(unsigned short a, unsigned char v) { mem[a] = v; }
unsigned char InZ80(unsigned short) { return 0xff; }
void OutZ80(unsigned short, unsigned char) {}
void PatchZ80(Z80 *) {}
word LoopZ80(Z80 *) { return INT_NONE; }
}

static Z80 cpu;

static const uint8_t OP_NOP = 0x00;
static const uint8_t OP_HALT = 0x76;
static const uint8_t OP_RET = 0xc9;
static const uint8_t OP_DI = 0xf3;

void setUp(void) {
  memset(mem, 0, sizeof(mem));
  memset(&cpu, 0, sizeof(cpu));
  cpu.IFF = IFF_IM1; // DI state, IM 1
  cpu.SP.W = 0x8000;
}
void tearDown(void) {}

static void test_ei_ret_irq_after_ret(void) {
  mem[0] = OP_EI;
  mem[1] = OP_RET;
  mem[0x8000] = 0x34;
  mem[0x8001] = 0x12;
  StepZ80(&cpu);
  TEST_ASSERT_TRUE(cpu.IFF & IFF_1);
  TEST_ASSERT_TRUE(cpu.IFF & IFF_2);
  TEST_ASSERT_FALSE(z80IrqReady(cpu));
  StepZ80(&cpu);
  TEST_ASSERT_EQUAL_HEX16(0x1234, cpu.PC.W);
  TEST_ASSERT_TRUE(z80IrqReady(cpu));
  IntZ80(&cpu, INT_RST38);
  TEST_ASSERT_EQUAL_HEX16(0x0038, cpu.PC.W);
  TEST_ASSERT_EQUAL_HEX8(0x34, mem[0x8000]); // pushed return address
  TEST_ASSERT_EQUAL_HEX8(0x12, mem[0x8001]);
}

static void test_di_after_ei_cancels(void) {
  mem[0] = OP_EI;
  mem[1] = OP_DI;
  StepZ80(&cpu);
  StepZ80(&cpu);
  TEST_ASSERT_EQUAL_HEX8(0, cpu.IFF & (IFF_1 | IFF_2 | IFF_SHADOW));
  TEST_ASSERT_FALSE(z80IrqReady(cpu));
}

static void test_ei_ei_rearms(void) {
  mem[0] = OP_EI;
  mem[1] = OP_EI;
  mem[2] = OP_NOP;
  StepZ80(&cpu);
  StepZ80(&cpu);
  TEST_ASSERT_FALSE(z80IrqReady(cpu));
  StepZ80(&cpu);
  TEST_ASSERT_TRUE(z80IrqReady(cpu));
}

static void test_ei_halt_wakes(void) {
  mem[0] = OP_EI;
  mem[1] = OP_HALT;
  StepZ80(&cpu);
  StepZ80(&cpu);
  TEST_ASSERT_TRUE(cpu.IFF & IFF_HALT);
  TEST_ASSERT_TRUE(z80IrqReady(cpu));
  IntZ80(&cpu, INT_RST38);
  TEST_ASSERT_EQUAL_HEX16(0x0038, cpu.PC.W);
  TEST_ASSERT_EQUAL_HEX8(0x02, mem[0x7ffe]); // returns past HALT
}

static void test_nmi_in_shadow(void) {
  mem[0] = OP_EI;
  StepZ80(&cpu);
  IntZ80(&cpu, INT_NMI);
  TEST_ASSERT_EQUAL_HEX16(0x0066, cpu.PC.W);
  TEST_ASSERT_FALSE(cpu.IFF & IFF_1);
  TEST_ASSERT_TRUE(cpu.IFF & IFF_2);
  StepZ80(&cpu); // NMI handler's first instruction ends the shadow
  TEST_ASSERT_FALSE(cpu.IFF & IFF_SHADOW);
}

// Codes.h reuses the opcode variable for operands: an operand 0xfb is no EI
static void test_operand_fb_no_shadow(void) {
  cpu.IFF |= IFF_1 | IFF_2;
  mem[0] = 0xe6; // AND $FB
  mem[1] = 0xfb;
  StepZ80(&cpu);
  TEST_ASSERT_TRUE(z80IrqReady(cpu));
}

static void test_ei_costs_four_cycles(void) {
  mem[0] = OP_EI;
  TEST_ASSERT_EQUAL_INT(4, z80StepCycles(cpu));
}

int main(int, char **) {
  UNITY_BEGIN();
  RUN_TEST(test_ei_ret_irq_after_ret);
  RUN_TEST(test_di_after_ei_cancels);
  RUN_TEST(test_ei_ei_rearms);
  RUN_TEST(test_ei_halt_wakes);
  RUN_TEST(test_nmi_in_shadow);
  RUN_TEST(test_operand_fb_no_shadow);
  RUN_TEST(test_ei_costs_four_cycles);
  return UNITY_END();
}
