#include <string.h>
#include <unity.h>

#include "../../src/emulation/z80_map.h"

static Z80Map map;
static uint8_t rom[0x4000], ram[0x1000];

void setUp(void) {
  map = Z80Map();
  memset(ram, 0, sizeof(ram));
  for (unsigned i = 0; i < sizeof(rom); i++) {
    rom[i] = (uint8_t)(i * 7);
  }
}
void tearDown(void) {}

// nothing mapped: every access is the machine's
static void test_empty_map_has_no_pages(void) {
  for (uint32_t a = 0; a < 0x10000; a += Z80Map::PAGE_BYTES) {
    TEST_ASSERT_NULL(map.readPage(a));
    TEST_ASSERT_NULL(map.writePage(a));
    TEST_ASSERT_NULL(map.fetchPage(a));
  }
  TEST_ASSERT_NULL(Z80Map::none().readPage(0x1234));
}

static void test_read_and_fetch_follow_the_mapping(void) {
  map.mapRead(0x0000, 0x3fff, rom);
  TEST_ASSERT_EQUAL_HEX8(rom[0x0000], map.readPage(0x0000)[Z80Map::offset(0x0000)]);
  TEST_ASSERT_EQUAL_HEX8(rom[0x2abc], map.readPage(0x2abc)[Z80Map::offset(0x2abc)]);
  TEST_ASSERT_EQUAL_HEX8(rom[0x3fff], map.readPage(0x3fff)[Z80Map::offset(0x3fff)]);
  TEST_ASSERT_NULL(map.readPage(0x4000));

  // opcodes are the data unless a machine maps them apart
  TEST_ASSERT_EQUAL_PTR(map.readPage(0x2abc), map.fetchPage(0x2abc));
  TEST_ASSERT_NULL(map.writePage(0x2abc));  // ROM
}

// a mirror is the same memory mapped at a second range
static void test_mirror_and_write(void) {
  map.mapRead(0x4000, 0x4fff, ram);
  map.mapWrite(0x4000, 0x4fff, ram);
  map.mapRead(0xc000, 0xcfff, ram);
  map.mapWrite(0xc000, 0xcfff, ram);

  map.writePage(0xc123)[Z80Map::offset(0xc123)] = 0x5a;
  TEST_ASSERT_EQUAL_HEX8(0x5a, map.readPage(0x4123)[Z80Map::offset(0x4123)]);
  TEST_ASSERT_EQUAL_HEX8(0x5a, ram[0x123]);
}

// encrypted sets: opcode fetches read another table than data reads
static void test_fetch_mapped_apart(void) {
  static uint8_t opcodes[0x4000];
  opcodes[0x10] = 0xc3;
  map.mapRead(0x0000, 0x3fff, rom);
  map.mapFetch(0x0000, 0x3fff, opcodes);
  TEST_ASSERT_EQUAL_HEX8(0xc3, map.fetchPage(0x0010)[Z80Map::offset(0x0010)]);
  TEST_ASSERT_EQUAL_HEX8(rom[0x10], map.readPage(0x0010)[Z80Map::offset(0x0010)]);

  // mapping the data again (bank switch) does not move the opcodes
  map.mapRead(0x0000, 0x3fff, rom);
  TEST_ASSERT_EQUAL_HEX8(0xc3, map.fetchPage(0x0010)[Z80Map::offset(0x0010)]);
}

// encrypted opcodes decoded by the machine: data mapped, fetch not
static void test_unmap_fetch(void) {
  map.mapRead(0x0000, 0x3fff, rom);
  map.unmapFetch(0x0000, 0x3fff);
  TEST_ASSERT_NULL(map.fetchPage(0x2abc));
  TEST_ASSERT_EQUAL_HEX8(rom[0x2abc], map.readPage(0x2abc)[Z80Map::offset(0x2abc)]);

  // start() runs twice: mapping the data again keeps the fetch unmapped
  map.mapRead(0x0000, 0x3fff, rom);
  TEST_ASSERT_NULL(map.fetchPage(0x2abc));
  TEST_ASSERT_NOT_NULL(map.readPage(0x2abc));
}

static void test_unmap(void) {
  map.mapRead(0x0000, 0x3fff, rom);
  map.mapWrite(0x0000, 0x0fff, ram);
  map.unmap(0x0000, 0x0fff);
  TEST_ASSERT_NULL(map.readPage(0x0800));
  TEST_ASSERT_NULL(map.writePage(0x0800));
  TEST_ASSERT_NOT_NULL(map.readPage(0x1000));
}

// the smallest block: 1 KB of RAM between registers and a hole
static void test_one_kb_page(void) {
  map.mapRead(0x9000, 0x93ff, ram);
  map.mapWrite(0x9000, 0x93ff, ram);
  map.writePage(0x93ff)[Z80Map::offset(0x93ff)] = 0xa5;
  TEST_ASSERT_EQUAL_HEX8(0xa5, ram[0x3ff]);
  TEST_ASSERT_NULL(map.readPage(0x8fff));
  TEST_ASSERT_NULL(map.readPage(0x9400));
  TEST_ASSERT_NULL(map.writePage(0x9400));
}

int main(int, char **) {
  UNITY_BEGIN();
  RUN_TEST(test_empty_map_has_no_pages);
  RUN_TEST(test_read_and_fetch_follow_the_mapping);
  RUN_TEST(test_mirror_and_write);
  RUN_TEST(test_fetch_mapped_apart);
  RUN_TEST(test_unmap_fetch);
  RUN_TEST(test_unmap);
  RUN_TEST(test_one_kb_page);
  return UNITY_END();
}
