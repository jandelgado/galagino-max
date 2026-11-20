// Z8002 core: dispatch table, galagino bus, NVI, invalid opcodes, two CPUs.
// Programs are hand assembled; encodings follow the MAME handler names
// (Z21_0000_dddd_imm16 = 0x210d imm16).
#include <string.h>
#include <unity.h>

#define private public
#include "../../src/cpus/z8002/z8002.cpp"
#undef private

static const int PAGES = 256, PAGE_WORDS = 128, RAM_PAGES = 0xc0;
static const uint16_t HALT = 0x7a00, JR_SELF = 0xe8ff;
static const uint16_t RESET_PC = 0x0100, STACK = 0x9000, NVI_PC = 0x0200;

struct Machine {
  uint16_t mem[PAGES * PAGE_WORDS];
  const uint16_t *rpage[PAGES];
  uint16_t *wpage[PAGES];
  Z8002 cpu;
  // last writeIo call
  uint16_t ioAddr, ioData, ioMask;
  int ioWrites;
  // last readIo call
  uint16_t readAddr;
  int ioReads;
};

static Machine m1, m2;
static uint8_t tableMem[sizeof(Z8002::Tables)];
static const Z8002::Tables *tables;

static void writeIo(void *ctx, uint16_t addr, uint16_t data, uint16_t mask) {
  Machine &m = *(Machine *)ctx;
  m.ioAddr = addr;
  m.ioData = data;
  m.ioMask = mask;
  m.ioWrites++;
}

static const uint16_t READ_IO_XOR = 0x5a5a;
static const int READ_IO_PAGE = 0x40;

// a read I/O device answering address ^ READ_IO_XOR
static uint16_t readIo(void *ctx, uint16_t addr) {
  Machine &m = *(Machine *)ctx;
  m.readAddr = addr;
  m.ioReads++;
  return addr ^ READ_IO_XOR;
}

// memory as RAM below 0xc000, writes above reach writeIo; reset vector: FCW system mode
static void setupMachine(Machine &m, uint16_t fcw) {
  memset(m.mem, 0, sizeof(m.mem));
  m.ioWrites = 0;
  m.ioReads = 0;
  for (int p = 0; p < PAGES; p++) {
    m.rpage[p] = m.mem + p * PAGE_WORDS;
    m.wpage[p] = p < RAM_PAGES ? m.mem + p * PAGE_WORDS : nullptr;
  }
  m.mem[1] = fcw;
  m.mem[2] = RESET_PC;
  const Z8002::Bus bus = {&m, m.rpage, m.wpage, writeIo, readIo};
  m.cpu.attach(bus, tables);
  m.cpu.reset();
}

static void load(Machine &m, uint16_t addr, const uint16_t *code, size_t words) {
  memcpy(m.mem + addr / 2, code, words * 2);
}

void setUp(void) {
  if (!tables) {
    tables = Z8002::buildTables(tableMem);
  }
  setupMachine(m1, F_S_N);
  setupMachine(m2, F_S_N);
}
void tearDown(void) {}

// row MAME's init_tables gives an opcode: the last table row covering it
static int linearRow(uint16_t op) {
  int row = 0;
  for (const Z8002::Z8000_init *r = Z8002::table; r->size; r++) {
    if (op >= r->beg && op <= r->end && (op - r->beg) % r->step == 0) {
      row = r - Z8002::table;
    }
  }
  return row;
}

static void test_dispatch(void) {
  TEST_ASSERT_NOT_NULL(tables);
  TEST_ASSERT_TRUE(Z8002::table[Z8002::rowOf(tables, 0x2101)].opcode != &Z8002::zinvalid);
  TEST_ASSERT_TRUE(Z8002::table[Z8002::rowOf(tables, 0x8121)].opcode != &Z8002::zinvalid);
  for (uint32_t op = 0; op <= 0xffff; op++) {
    TEST_ASSERT_EQUAL_INT_MESSAGE(linearRow(op), Z8002::rowOf(tables, op), "row");
  }
}

static void test_ld_add(void) {
  const uint16_t code[] = {0x2101, 0x1234, 0x2102, 0x0001, 0x8121, HALT};
  load(m1, RESET_PC, code, 6);
  m1.cpu.run(200);
  TEST_ASSERT_EQUAL_HEX16(0x1235, m1.cpu.RW(1));
  TEST_ASSERT_TRUE(m1.cpu.halted());
}

static void test_byte_regs(void) {
  const uint16_t code[] = {0x2101, 0x5678, 0xc112, HALT};
  load(m1, RESET_PC, code, 4);
  m1.cpu.run(200);
  TEST_ASSERT_EQUAL_HEX16(0x1278, m1.cpu.RW(1));
}

static void test_ram_write(void) {
  const uint16_t code[] = {
      0x2101, 0xabcd,  // LD R1,#abcd
      0x6f01, 0x8000,  // LD 8000,R1
      0x6e01, 0x8003,  // LDB 8003,RH1
      0x6f01, 0xc000,  // LD c000,R1: unmapped
      0x6e09, 0xc101,  // LDB c101,RL1: unmapped, odd byte
      HALT};
  load(m1, RESET_PC, code, 11);
  m1.cpu.run(400);
  TEST_ASSERT_EQUAL_HEX16(0xabcd, m1.mem[0x8000 / 2]);
  TEST_ASSERT_EQUAL_HEX16(0x00ab, m1.mem[0x8002 / 2]);  // odd address = low byte
  TEST_ASSERT_EQUAL_INT(2, m1.ioWrites);
  TEST_ASSERT_EQUAL_HEX16(0xc100, m1.ioAddr);
  TEST_ASSERT_EQUAL_HEX16(0xcdcd, m1.ioData);
  TEST_ASSERT_EQUAL_HEX16(0x00ff, m1.ioMask);
}

static void test_byte_read(void) {
  const uint16_t code[] = {0x6009, 0x8001, 0x6001, 0x8000, HALT};  // LDB RL1,8001; LDB RH1,8000
  load(m1, RESET_PC, code, 5);
  m1.mem[0x8000 / 2] = 0x1234;
  m1.cpu.run(200);
  TEST_ASSERT_EQUAL_HEX16(0x1234, m1.cpu.RW(1));
}

// a nullptr read page sends data reads to readIo: word, odd and even byte
static void test_read_io(void) {
  m1.rpage[READ_IO_PAGE] = nullptr;
  const uint16_t code[] = {
      0x6101, 0x4000,  // LD R1,4000
      0x600a, 0x4003,  // LDB RL2,4003: odd byte = low
      0x6002, 0x40fe,  // LDB RH2,40fe: even byte = high
      HALT};
  load(m1, RESET_PC, code, 7);
  m1.cpu.run(300);
  TEST_ASSERT_EQUAL_HEX16(0x4000 ^ READ_IO_XOR, m1.cpu.RW(1));
  TEST_ASSERT_EQUAL_HEX16(0x1a58, m1.cpu.RW(2));   // 40fe ^ 5a5a high, 4002 ^ 5a5a low
  TEST_ASSERT_EQUAL_INT(3, m1.ioReads);
  TEST_ASSERT_EQUAL_HEX16(0x40fe, m1.readAddr);
}

static void nviProgram(Machine &m, uint16_t fcw) {
  setupMachine(m, fcw);
  const uint16_t code[] = {0x210f, STACK, JR_SELF};
  load(m, RESET_PC, code, 3);
  m.mem[0x18 / 2] = F_S_N;     // NVI FCW
  m.mem[0x1a / 2] = NVI_PC;
  m.mem[NVI_PC / 2] = HALT;
  m.cpu.run(100);
  m.cpu.setNvi(true);
  m.cpu.run(100);
}

static void test_nvi(void) {
  nviProgram(m1, F_S_N | F_NVIE);
  TEST_ASSERT_TRUE(m1.cpu.halted());
  TEST_ASSERT_EQUAL_HEX16(NVI_PC + 2, m1.cpu.pc());
  TEST_ASSERT_EQUAL_HEX16(STACK - 6, m1.cpu.RW(15));  // PC, FCW, tag pushed

  nviProgram(m2, F_S_N);
  TEST_ASSERT_FALSE(m2.cpu.halted());
  TEST_ASSERT_EQUAL_HEX16(RESET_PC + 4, m2.cpu.pc());
}

static void test_invalid(void) {
  const uint16_t code[] = {0x0c13, HALT};
  load(m1, RESET_PC, code, 2);
  m1.cpu.run(100);
  TEST_ASSERT_EQUAL_UINT32(1, m1.cpu.invalidOps());
  TEST_ASSERT_TRUE(m1.cpu.halted());
}

static void test_run_cycles(void) {
  const uint16_t code[] = {JR_SELF};
  load(m1, RESET_PC, code, 1);
  const int used = m1.cpu.run(100);
  TEST_ASSERT_TRUE(used >= 100 && used < 110);
}

static void test_two_cpus(void) {
  const uint16_t code1[] = {0x2101, 0x1111, HALT};
  const uint16_t code2[] = {0x2101, 0x2222, HALT};
  load(m1, RESET_PC, code1, 3);
  load(m2, RESET_PC, code2, 3);
  m1.cpu.run(100);
  m2.cpu.run(100);
  TEST_ASSERT_EQUAL_HEX16(0x1111, m1.cpu.RW(1));
  TEST_ASSERT_EQUAL_HEX16(0x2222, m2.cpu.RW(1));
}

int main(int, char **) {
  UNITY_BEGIN();
  RUN_TEST(test_dispatch);
  RUN_TEST(test_ld_add);
  RUN_TEST(test_byte_regs);
  RUN_TEST(test_ram_write);
  RUN_TEST(test_byte_read);
  RUN_TEST(test_read_io);
  RUN_TEST(test_nvi);
  RUN_TEST(test_invalid);
  RUN_TEST(test_run_cycles);
  RUN_TEST(test_two_cpus);
  return UNITY_END();
}
