#include <unity.h>
#include "../../src/hal/rp2350/pio/lane_line.h"

using namespace hal::pio;
using hal::dvi::Mirror;
using hal::tmds::LANE_WORDS;

void setUp(void) {}
void tearDown(void) {}

// The SIO encoder's doubled-pixel behaviour (data-bits balance, cleared per
// row), as the PiZero test image measured it.
struct ModelEncoder {
  int32_t disparity[LANES];

  void start() {
    for (uint32_t lane = 0; lane < LANES; lane++) {
      disparity[lane] = 0;
    }
  }
  // native RGB565 pair, pixel x in the low half: two words per lane
  void put(uint32_t pair, uint32_t *&l0, uint32_t *&l1, uint32_t *&l2) {
    for (uint32_t i = 0; i < 2; i++) {
      const uint32_t v = (pair >> (16 * i)) & 0xffffu;
      const uint8_t ch[LANES] = {(uint8_t)((v & 0x1fu) << 3), (uint8_t)(((v >> 5) & 0x3fu) << 2),
                                 (uint8_t)((v >> 11) << 3)};
      uint32_t *out[LANES] = {l0++, l1++, l2++};
      for (uint32_t lane = 0; lane < LANES; lane++) {
        const uint32_t a = hal::tmds::encode(ch[lane], &disparity[lane], hal::tmds::Balance::DATA_BITS);
        const uint32_t b = hal::tmds::encode(ch[lane], &disparity[lane], hal::tmds::Balance::DATA_BITS);
        *out[lane] = hal::tmds::lanePair(a, b);
      }
    }
  }
};

static LaneLine line;
static LaneIsland null_island;

static uint8_t decoded(uint32_t lane, uint32_t word, uint32_t symbol) {
  return hal::tmds::decode((line[lane][word] >> (symbol * hal::tmds::SYMBOL_BITS)) & hal::tmds::SYMBOL_MASK);
}

static void activeLine(void) {
  hal::hdmi::Packet p;
  hal::hdmi::nullPacket(p);
  laneIsland(null_island, p, hal::hdmi::VSync::OFF);
  lineWords(line, hal::hdmi::Line::ACTIVE, hal::hdmi::VSync::OFF, &null_island);
}

void test_black_line_decodes_black(void) {
  activeLine();
  for (uint32_t lane = 0; lane < LANES; lane++) {
    for (uint32_t w = PREFIX_WORDS; w < LANE_WORDS; w++) {
      TEST_ASSERT_EQUAL_UINT8(0, decoded(lane, w, 0));
      TEST_ASSERT_EQUAL_UINT8(0, decoded(lane, w, 1));
    }
  }
}

// island lane words at clock 24 (word 12), 18 of them, then the sync pulse
void test_island_at_clock_24(void) {
  activeLine();
  TEST_ASSERT_EQUAL_UINT32(12, ISLAND_CLOCK / 2);
  for (uint32_t lane = 0; lane < LANES; lane++) {
    for (uint32_t i = 0; i < ISLAND_LANE_WORDS; i++) {
      TEST_ASSERT_EQUAL_HEX32(null_island[lane][i], line[lane][ISLAND_CLOCK / 2 + i]);
    }
  }
  const uint32_t pulse = hal::hstx::SYNC_V1_H0 & hal::tmds::SYMBOL_MASK;
  TEST_ASSERT_EQUAL_HEX32(hal::tmds::lanePair(pulse, pulse), line[0][ISLAND_CLOCK / 2 + ISLAND_LANE_WORDS]);
}

static uint16_t spiPixel(uint32_t i) {
  const uint16_t native = (uint16_t)(i * 0x2b3du);
  return hal::dvi::swap565(native);
}

// channel values as the encoder sees them, MSB aligned
static uint8_t channel(uint16_t native, uint32_t lane) {
  if (lane == 0) {
    return (uint8_t)((native & 0x1fu) << 3);
  }
  if (lane == 1) {
    return (uint8_t)(((native >> 5) & 0x3fu) << 2);
  }
  return (uint8_t)((native >> 11) << 3);
}

static void checkRow(const uint16_t *row, uint16_t width, Mirror flip) {
  const uint32_t first = PREFIX_WORDS + (PIXEL_WORDS - width) / 2;
  for (uint32_t x = 0; x < width; x++) {
    const uint32_t src = flip == Mirror::ON ? width - 1 - x : x;
    const uint16_t native = hal::dvi::swap565(row[src]);
    for (uint32_t lane = 0; lane < LANES; lane++) {
      TEST_ASSERT_EQUAL_UINT8(channel(native, lane), decoded(lane, first + x, 0));
      TEST_ASSERT_EQUAL_UINT8(channel(native, lane), decoded(lane, first + x, 1));
    }
  }
}

void test_encode_row_roundtrip(void) {
  activeLine();
  uint16_t row[256];
  for (uint32_t i = 0; i < 256; i++) {
    row[i] = spiPixel(i);
  }
  ModelEncoder enc;
  encodeRow(line, row, 256, Mirror::OFF, enc);
  checkRow(row, 256, Mirror::OFF);
}

void test_flip_x(void) {
  activeLine();
  uint16_t row[240];
  for (uint32_t i = 0; i < 240; i++) {
    row[i] = spiPixel(i);
  }
  ModelEncoder enc;
  encodeRow(line, row, 240, Mirror::ON, enc);
  checkRow(row, 240, Mirror::ON);
}

// 256 then 224 wide: the words outside 224 are black again
void test_lane_line_clears_border(void) {
  activeLine();
  uint16_t row[256];
  for (uint32_t i = 0; i < 256; i++) {
    row[i] = hal::dvi::swap565(0xffff);
  }
  ModelEncoder enc;
  encodeRow(line, row, 256, Mirror::OFF, enc);
  clearBorder(line, 256, 224);
  encodeRow(line, row, 224, Mirror::OFF, enc);

  const uint32_t first = PREFIX_WORDS + (PIXEL_WORDS - 224) / 2;
  for (uint32_t lane = 0; lane < LANES; lane++) {
    for (uint32_t w = PREFIX_WORDS; w < LANE_WORDS; w++) {
      const bool picture = w >= first && w < first + 224;
      if (!picture) {
        TEST_ASSERT_EQUAL_HEX32(BLACK_PAIR, line[lane][w]);
      }
    }
  }
}

// after a resync (built = PIXEL_WORDS) every word outside the picture is black
void test_lane_line_clears_full_border(void) {
  activeLine();
  for (uint32_t lane = 0; lane < LANES; lane++) {
    for (uint32_t w = PREFIX_WORDS; w < LANE_WORDS; w++) {
      line[lane][w] = 0;
    }
  }
  clearBorder(line, PIXEL_WORDS, 224);

  const uint32_t first = PREFIX_WORDS + (PIXEL_WORDS - 224) / 2;
  for (uint32_t lane = 0; lane < LANES; lane++) {
    for (uint32_t w = PREFIX_WORDS; w < LANE_WORDS; w++) {
      const bool picture = w >= first && w < first + 224;
      TEST_ASSERT_EQUAL_HEX32(picture ? 0 : BLACK_PAIR, line[lane][w]);
    }
  }
}

// width 0: the whole picture area goes black
void test_lane_line_clears_to_zero_width(void) {
  activeLine();
  for (uint32_t lane = 0; lane < LANES; lane++) {
    for (uint32_t w = PREFIX_WORDS; w < LANE_WORDS; w++) {
      line[lane][w] = 0;
    }
  }
  clearBorder(line, PIXEL_WORDS, 0);

  for (uint32_t lane = 0; lane < LANES; lane++) {
    for (uint32_t w = PREFIX_WORDS; w < LANE_WORDS; w++) {
      TEST_ASSERT_EQUAL_HEX32(BLACK_PAIR, line[lane][w]);
    }
  }
}

// a sample packet written into a line equals the island built ahead
// lane 0 ping on DMA channel 3, pong on channel 7
const uint32_t PING_BIT = 1u << 3;
const uint32_t PONG_BIT = 1u << 7;

void test_finished_buffer_expected(void) {
  TEST_ASSERT_EQUAL_UINT32(0, finishedBuffer(PING_BIT, PING_BIT, PONG_BIT, 0));
  TEST_ASSERT_EQUAL_UINT32(1, finishedBuffer(PONG_BIT, PING_BIT, PONG_BIT, 1));
  // both pending (a late IRQ): the expected one first, the other stays pending
  TEST_ASSERT_EQUAL_UINT32(1, finishedBuffer(PING_BIT | PONG_BIT, PING_BIT, PONG_BIT, 1));
}

// a stale toggle (spurious entry after a resync) follows the hardware
void test_finished_buffer_follows_hardware(void) {
  TEST_ASSERT_EQUAL_UINT32(1, finishedBuffer(PONG_BIT, PING_BIT, PONG_BIT, 0));
  TEST_ASSERT_EQUAL_UINT32(0, finishedBuffer(PING_BIT, PING_BIT, PONG_BIT, 1));
}

void test_finished_buffer_spurious(void) {
  TEST_ASSERT_EQUAL_UINT32(NO_BUFFER, finishedBuffer(0, PING_BIT, PONG_BIT, 0));
  TEST_ASSERT_EQUAL_UINT32(NO_BUFFER, finishedBuffer(1u << 4, PING_BIT, PONG_BIT, 1));
}

void test_put_packet_matches_island(void) {
  activeLine();
  hal::hdmi::Packet p;
  hal::hdmi::aviInfoFrame(p);
  LaneIsland island;
  laneIsland(island, p, hal::hdmi::VSync::PULSE);
  putPacket(line, p, hal::hdmi::VSync::PULSE);
  for (uint32_t lane = 0; lane < LANES; lane++) {
    for (uint32_t i = 0; i < ISLAND_LANE_WORDS; i++) {
      TEST_ASSERT_EQUAL_HEX32(island[lane][i], line[lane][ISLAND_CLOCK / 2 + i]);
    }
  }
}

int main(int, char **) {
  UNITY_BEGIN();
  RUN_TEST(test_black_line_decodes_black);
  RUN_TEST(test_island_at_clock_24);
  RUN_TEST(test_encode_row_roundtrip);
  RUN_TEST(test_flip_x);
  RUN_TEST(test_lane_line_clears_border);
  RUN_TEST(test_lane_line_clears_full_border);
  RUN_TEST(test_lane_line_clears_to_zero_width);
  RUN_TEST(test_put_packet_matches_island);
  RUN_TEST(test_finished_buffer_expected);
  RUN_TEST(test_finished_buffer_follows_hardware);
  RUN_TEST(test_finished_buffer_spurious);
  return UNITY_END();
}
