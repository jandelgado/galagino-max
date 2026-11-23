#include <unity.h>

#include "../../src/emulation/spriteflip.h"

void setUp(void) {}
void tearDown(void) {}

static void test_rev2bpp(void) {
  TEST_ASSERT_EQUAL_HEX32(0x40000000, rev2bpp(0x00000001));
  TEST_ASSERT_EQUAL_HEX32(0xC0000000, rev2bpp(0x00000003));
  TEST_ASSERT_EQUAL_HEX32(0x1B1B1B1B, rev2bpp(0xE4E4E4E4));
  TEST_ASSERT_EQUAL_HEX32(0x12345678, rev2bpp(rev2bpp(0x12345678)));
}

static void test_rev4bpp(void) {
  TEST_ASSERT_EQUAL_HEX32(0x87654321, rev4bpp(0x12345678));
  TEST_ASSERT_EQUAL_HEX32(0xF0000000, rev4bpp(0x0000000F));
}

int main(int argc, char **argv) {
  UNITY_BEGIN();
  RUN_TEST(test_rev2bpp);
  RUN_TEST(test_rev4bpp);
  return UNITY_END();
}
