#include <unity.h>
#include "../../src/hal/rp2350/hstx/hdmi_line.h"
#include "../../src/hal/rp2350/pio/tmds_lane.h"

using namespace hal::tmds;

void setUp(void) {}
void tearDown(void) {}

static void test_encode_black_twice(void) {
  int32_t disparity = 0;
  TEST_ASSERT_EQUAL_HEX32(0x100, encode(0x00, &disparity));
  TEST_ASSERT_EQUAL_INT32(-8, disparity);
  TEST_ASSERT_EQUAL_HEX32(0x3ff, encode(0x00, &disparity));
  TEST_ASSERT_EQUAL_INT32(2, disparity);
}

// The RP2350 SIO encoder counts only the 8 data bits: black never corrects.
static void test_encode_black_data_bits(void) {
  int32_t disparity = 0;
  for (uint32_t i = 0; i < 6; i++) {
    TEST_ASSERT_EQUAL_HEX32(0x100, encode(0x00, &disparity, Balance::DATA_BITS));
    TEST_ASSERT_EQUAL_HEX32(0x3ff, encode(0x00, &disparity, Balance::DATA_BITS));
    TEST_ASSERT_EQUAL_INT32(0, disparity);
  }
}

static void test_encode_data_bits_inverts_as_dvi(void) {
  int32_t disparity = 0;
  TEST_ASSERT_EQUAL_HEX32(0x1f8, encode(0x08, &disparity, Balance::DATA_BITS));
  TEST_ASSERT_EQUAL_HEX32(0x307, encode(0x08, &disparity, Balance::DATA_BITS));
  TEST_ASSERT_EQUAL_INT32(0, disparity);
}

static void test_roundtrip_stays_balanced(void) {
  int32_t disparity = 0;
  for (uint32_t i = 0; i < 4096; i++) {
    const uint8_t d = (uint8_t)(i * 37 + (i >> 8));
    const uint32_t symbol = encode(d, &disparity);
    TEST_ASSERT_EQUAL_HEX8(d, decode(symbol));
    TEST_ASSERT_TRUE(disparity >= -10 && disparity <= 10);
  }
}

static void test_balance(void) {
  TEST_ASSERT_EQUAL_INT32(-8, balance(0x100));
  TEST_ASSERT_EQUAL_INT32(10, balance(0x3ff));
}

static void test_split_lanes(void) {
  const uint32_t raw[2] = {hal::hstx::SYNC_V1_H1, hal::hstx::SYNC_V1_H0};
  uint32_t l0, l1, l2;
  splitLanes(raw, 2, &l0, &l1, &l2);
  TEST_ASSERT_EQUAL_HEX32(lanePair(hal::hstx::TMDS_CTRL_11, hal::hstx::TMDS_CTRL_10), l0);
  TEST_ASSERT_EQUAL_HEX32(lanePair(hal::hstx::TMDS_CTRL_00, hal::hstx::TMDS_CTRL_00), l1);
  TEST_ASSERT_EQUAL_HEX32(l1, l2);
}

int main(int, char **) {
  UNITY_BEGIN();
  RUN_TEST(test_encode_black_twice);
  RUN_TEST(test_encode_black_data_bits);
  RUN_TEST(test_encode_data_bits_inverts_as_dvi);
  RUN_TEST(test_roundtrip_stays_balanced);
  RUN_TEST(test_balance);
  RUN_TEST(test_split_lanes);
  return UNITY_END();
}
