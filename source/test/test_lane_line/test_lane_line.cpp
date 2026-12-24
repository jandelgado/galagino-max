#include <unity.h>
#include "../../src/hal/rp2350/pio/lane_line.h"

using namespace hal::pio;
using hal::dvi::Mirror;
using hal::hdmi::Line;
using hal::hdmi::VSync;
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

// Whole 800 clock line as the scanout sent it before the header/body
// split (frozen copy): the oracle for headers and body words.
typedef uint32_t WholeLine[LANES][LANE_WORDS];

static void referenceLine(WholeLine &out, Line kind, VSync v, const LaneIsland *null) {
  using namespace hal::hstx;
  static uint32_t raw[hal::tmds::LINE_CLOCKS];
  const bool vpulse = v == VSync::PULSE;
  const uint32_t idle = vpulse ? SYNC_V0_H1 : SYNC_V1_H1;
  const uint32_t pulse = vpulse ? SYNC_V0_H0 : SYNC_V1_H0;
  const uint32_t syncEnd = H_FRONT_PORCH + H_SYNC_WIDTH;
  const uint32_t videoPreamble = H_BLANK - hal::hdmi::W_VIDEO_GUARD - hal::hdmi::W_PREAMBLE;

  for (uint32_t x = 0; x < hal::tmds::LINE_CLOCKS; x++) {
    uint32_t w = idle;
    if (x >= H_FRONT_PORCH && x < syncEnd) {
      const bool preamble = null && x < ISLAND_CLOCK;
      w = preamble ? (vpulse ? hal::hdmi::DATA_PREAMBLE_V0 : hal::hdmi::DATA_PREAMBLE_V1) : pulse;
    }
    if (null && kind == Line::ACTIVE && x >= videoPreamble && x < H_BLANK) {
      w = x < H_BLANK - hal::hdmi::W_VIDEO_GUARD ? hal::hdmi::VIDEO_PREAMBLE : hal::hdmi::VIDEO_GUARD;
    }
    raw[x] = w;
  }
  hal::tmds::splitLanes(raw, hal::tmds::LINE_CLOCKS, out[0], out[1], out[2]);

  if (null) {
    for (uint32_t lane = 0; lane < LANES; lane++) {
      for (uint32_t i = 0; i < ISLAND_LANE_WORDS; i++) {
        out[lane][ISLAND_CLOCK / 2 + i] = (*null)[lane][i];
      }
    }
  }
  if (kind == Line::BLANK) {
    return;
  }
  for (uint32_t lane = 0; lane < LANES; lane++) {
    for (uint32_t i = PREFIX_WORDS; i < LANE_WORDS; i++) {
      out[lane][i] = BLACK_PAIR;
    }
  }
}

static WholeLine ref;
static LaneHeader header;
static LaneBody body;
static LaneIsland null_island[2];  // [vsync pulse]

static void nullIslands(void) {
  hal::hdmi::Packet p;
  hal::hdmi::nullPacket(p);
  laneIsland(null_island[0], p, VSync::OFF);
  laneIsland(null_island[1], p, VSync::PULSE);
}

static uint8_t decoded(uint32_t lane, uint32_t word, uint32_t symbol) {
  return hal::tmds::decode((body[lane][word] >> (symbol * hal::tmds::SYMBOL_BITS)) & hal::tmds::SYMBOL_MASK);
}

static void blackBody(void) {
  for (uint32_t lane = 0; lane < LANES; lane++) {
    for (uint32_t w = 0; w < PIXEL_WORDS; w++) {
      body[lane][w] = BLACK_PAIR;
    }
  }
}

static void checkHeader(Line kind, VSync v, const LaneIsland *null) {
  referenceLine(ref, kind, v, null);
  headerWords(header, kind, v, null);
  for (uint32_t lane = 0; lane < LANES; lane++) {
    TEST_ASSERT_EQUAL_HEX32_ARRAY(ref[lane], header[lane], PREFIX_WORDS);
  }
}

// headers equal the first 80 words of the whole line, HDMI and plain DVI
void test_header_matches_line(void) {
  nullIslands();
  checkHeader(Line::BLANK, VSync::OFF, &null_island[0]);
  checkHeader(Line::BLANK, VSync::PULSE, &null_island[1]);
  checkHeader(Line::ACTIVE, VSync::OFF, &null_island[0]);
  checkHeader(Line::BLANK, VSync::OFF, nullptr);
  checkHeader(Line::BLANK, VSync::PULSE, nullptr);
  checkHeader(Line::ACTIVE, VSync::OFF, nullptr);
}

static void checkBody(Line kind, VSync v, const LaneIsland *null) {
  referenceLine(ref, kind, v, null);
  for (uint32_t lane = 0; lane < LANES; lane++) {
    const uint32_t want = kind == Line::BLANK ? blankBody(lane, v) : BLACK_PAIR;
    for (uint32_t w = PREFIX_WORDS; w < LANE_WORDS; w++) {
      TEST_ASSERT_EQUAL_HEX32(want, ref[lane][w]);
    }
  }
}

// one constant word per lane fills the body of blank and black lines
void test_body_words_match_line(void) {
  nullIslands();
  checkBody(Line::BLANK, VSync::OFF, &null_island[0]);
  checkBody(Line::BLANK, VSync::PULSE, &null_island[1]);
  checkBody(Line::ACTIVE, VSync::OFF, &null_island[0]);
  checkBody(Line::BLANK, VSync::OFF, nullptr);
  checkBody(Line::BLANK, VSync::PULSE, nullptr);
}

// an island written into a header equals the whole line built with it
void test_header_island_matches_line(void) {
  hal::hdmi::Packet p;
  hal::hdmi::aviInfoFrame(p);
  LaneIsland avi;
  laneIsland(avi, p, VSync::OFF);
  nullIslands();
  headerWords(header, Line::ACTIVE, VSync::OFF, &null_island[0]);
  putIsland(header, avi);
  referenceLine(ref, Line::ACTIVE, VSync::OFF, &avi);
  for (uint32_t lane = 0; lane < LANES; lane++) {
    TEST_ASSERT_EQUAL_HEX32_ARRAY(ref[lane], header[lane], PREFIX_WORDS);
  }
}

void test_black_pair_decodes_black(void) {
  blackBody();
  for (uint32_t lane = 0; lane < LANES; lane++) {
    for (uint32_t w = 0; w < PIXEL_WORDS; w++) {
      TEST_ASSERT_EQUAL_UINT8(0, decoded(lane, w, 0));
      TEST_ASSERT_EQUAL_UINT8(0, decoded(lane, w, 1));
    }
  }
}

// island lane words at clock 24 (word 12), 18 of them, then the sync pulse
void test_island_at_clock_24(void) {
  nullIslands();
  headerWords(header, Line::ACTIVE, VSync::OFF, &null_island[0]);
  TEST_ASSERT_EQUAL_UINT32(12, ISLAND_CLOCK / 2);
  for (uint32_t lane = 0; lane < LANES; lane++) {
    for (uint32_t i = 0; i < ISLAND_LANE_WORDS; i++) {
      TEST_ASSERT_EQUAL_HEX32(null_island[0][lane][i], header[lane][ISLAND_CLOCK / 2 + i]);
    }
  }
  const uint32_t pulse = hal::hstx::SYNC_V1_H0 & hal::tmds::SYMBOL_MASK;
  TEST_ASSERT_EQUAL_HEX32(hal::tmds::lanePair(pulse, pulse), header[0][ISLAND_CLOCK / 2 + ISLAND_LANE_WORDS]);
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
  const uint32_t first = (PIXEL_WORDS - width) / 2;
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
  blackBody();
  uint16_t row[256];
  for (uint32_t i = 0; i < 256; i++) {
    row[i] = spiPixel(i);
  }
  ModelEncoder enc;
  encodeRow(body, row, nullptr, 256, Mirror::OFF, enc);
  checkRow(row, 256, Mirror::OFF);
}

void test_flip_x(void) {
  blackBody();
  uint16_t row[240];
  for (uint32_t i = 0; i < 240; i++) {
    row[i] = spiPixel(i);
  }
  ModelEncoder enc;
  encodeRow(body, row, nullptr, 240, Mirror::ON, enc);
  checkRow(row, 240, Mirror::ON);
}

// two rows: the picture is their average, both orientations
void test_encode_row_blends(void) {
  uint16_t a[240];
  uint16_t b[240];
  uint16_t mixed[240];
  for (uint32_t i = 0; i < 240; i++) {
    a[i] = spiPixel(i);
    b[i] = spiPixel(i * 7 + 91);
    mixed[i] = hal::dvi::swap565(hal::dvi::avg565(hal::dvi::swap565(a[i]), hal::dvi::swap565(b[i])));
  }
  ModelEncoder enc;
  blackBody();
  encodeRow(body, a, b, 240, Mirror::OFF, enc);
  checkRow(mixed, 240, Mirror::OFF);
  blackBody();
  encodeRow(body, a, b, 240, Mirror::ON, enc);
  checkRow(mixed, 240, Mirror::ON);
}

// 256 then 224 wide: the words outside 224 are black again
void test_lane_line_clears_border(void) {
  blackBody();
  uint16_t row[256];
  for (uint32_t i = 0; i < 256; i++) {
    row[i] = hal::dvi::swap565(0xffff);
  }
  ModelEncoder enc;
  encodeRow(body, row, nullptr, 256, Mirror::OFF, enc);
  clearBorder(body, 256, 224);
  encodeRow(body, row, nullptr, 224, Mirror::OFF, enc);

  const uint32_t first = (PIXEL_WORDS - 224) / 2;
  for (uint32_t lane = 0; lane < LANES; lane++) {
    for (uint32_t w = 0; w < PIXEL_WORDS; w++) {
      const bool picture = w >= first && w < first + 224;
      if (!picture) {
        TEST_ASSERT_EQUAL_HEX32(BLACK_PAIR, body[lane][w]);
      }
    }
  }
}

static void zeroBody(void) {
  for (uint32_t lane = 0; lane < LANES; lane++) {
    for (uint32_t w = 0; w < PIXEL_WORDS; w++) {
      body[lane][w] = 0;
    }
  }
}

// after a resync (built = PIXEL_WORDS) every word outside the picture is black
void test_lane_line_clears_full_border(void) {
  zeroBody();
  clearBorder(body, PIXEL_WORDS, 224);

  const uint32_t first = (PIXEL_WORDS - 224) / 2;
  for (uint32_t lane = 0; lane < LANES; lane++) {
    for (uint32_t w = 0; w < PIXEL_WORDS; w++) {
      const bool picture = w >= first && w < first + 224;
      TEST_ASSERT_EQUAL_HEX32(picture ? 0 : BLACK_PAIR, body[lane][w]);
    }
  }
}

// width 0: the whole picture area goes black
void test_lane_line_clears_to_zero_width(void) {
  zeroBody();
  clearBorder(body, PIXEL_WORDS, 0);

  for (uint32_t lane = 0; lane < LANES; lane++) {
    for (uint32_t w = 0; w < PIXEL_WORDS; w++) {
      TEST_ASSERT_EQUAL_HEX32(BLACK_PAIR, body[lane][w]);
    }
  }
}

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

// a sample packet written into a header equals the island built ahead
void test_put_packet_matches_island(void) {
  nullIslands();
  headerWords(header, Line::BLANK, VSync::PULSE, &null_island[1]);
  hal::hdmi::Packet p;
  hal::hdmi::aviInfoFrame(p);
  LaneIsland island;
  laneIsland(island, p, VSync::PULSE);
  putPacket(header, p, VSync::PULSE);
  for (uint32_t lane = 0; lane < LANES; lane++) {
    for (uint32_t i = 0; i < ISLAND_LANE_WORDS; i++) {
      TEST_ASSERT_EQUAL_HEX32(island[lane][i], header[lane][ISLAND_CLOCK / 2 + i]);
    }
  }
}

// lane words of any packet equal the HSTX words split into lanes
void test_lane_island_matches_hstx(void) {
  uint32_t rnd = 0x2545f491;
  for (uint32_t n = 0; n < 2000; n++) {
    hal::hdmi::Packet p;
    uint8_t *bytes = (uint8_t *)&p;
    for (uint32_t i = 0; i < sizeof(p); i++) {
      rnd ^= rnd << 13;
      rnd ^= rnd >> 17;
      rnd ^= rnd << 5;
      bytes[i] = (uint8_t)rnd;
    }
    const VSync v = n % 2 ? VSync::PULSE : VSync::OFF;
    uint32_t raw[hal::hdmi::ISLAND_WORDS];
    hal::hdmi::encodeIsland(raw, p, v);
    LaneIsland want;
    hal::tmds::splitLanes(raw, hal::hdmi::ISLAND_WORDS, want[0], want[1], want[2]);

    LaneIsland island;
    laneIsland(island, p, v);
    for (uint32_t lane = 0; lane < LANES; lane++) {
      TEST_ASSERT_EQUAL_HEX32_ARRAY(want[lane], island[lane], ISLAND_LANE_WORDS);
    }
  }
}

// rows of a 1.5x picture without blending, line by line: a repeated row is
// not encoded again, and an encode never hits the buffer on air
void test_picture_buffers_repeat_rows(void) {
  static const uint32_t ROWS = 288, PICTURE_LINES = 432, WIDTH = 256;
  static uint16_t frame[ROWS];
  PictureBuffers buffers;
  uint32_t encoded = 0;
  const uint16_t *held[2] = {nullptr, nullptr}; // row in each buffer
  uint32_t on_air = 2;
  for (uint32_t line = 0; line < PICTURE_LINES; line++) {
    uint32_t q;
    const uint16_t *row = &frame[hal::dvi::scaleRow(line, ROWS, PICTURE_LINES, &q)];
    const bool encode = buffers.next(line, row, 0, WIDTH, Mirror::OFF);
    const uint32_t b = buffers.index();
    if (encode) {
      TEST_ASSERT_NOT_EQUAL(on_air, b);
      held[b] = row;
      encoded++;
    }
    TEST_ASSERT_EQUAL_PTR(row, held[b]);
    on_air = b;
  }
  TEST_ASSERT_EQUAL_UINT32(ROWS, encoded);
}

// a blended line is its own: neither side of it is reused
void test_picture_buffers_blend(void) {
  static uint16_t row[1];
  PictureBuffers buffers;
  TEST_ASSERT_TRUE(buffers.next(10, row, 0, 256, Mirror::OFF));
  TEST_ASSERT_TRUE(buffers.next(11, row, 2, 256, Mirror::OFF));
  TEST_ASSERT_TRUE(buffers.next(12, row, 0, 256, Mirror::OFF));
  TEST_ASSERT_FALSE(buffers.next(13, row, 0, 256, Mirror::OFF));
}

// the same row in the next frame, or after a black line, holds new pixels;
// a width or mirror change shows at once
void test_picture_buffers_encode_again(void) {
  static uint16_t row[1];
  PictureBuffers buffers;
  TEST_ASSERT_TRUE(buffers.next(24, row, 0, 256, Mirror::OFF));
  TEST_ASSERT_TRUE(buffers.next(24, row, 0, 256, Mirror::OFF));
  TEST_ASSERT_TRUE(buffers.next(26, row, 0, 256, Mirror::OFF));
  TEST_ASSERT_TRUE(buffers.next(27, row, 0, 224, Mirror::OFF));
  TEST_ASSERT_TRUE(buffers.next(28, row, 0, 224, Mirror::ON));
  TEST_ASSERT_FALSE(buffers.next(29, row, 0, 224, Mirror::ON));
}

int main(int, char **) {
  UNITY_BEGIN();
  RUN_TEST(test_header_matches_line);
  RUN_TEST(test_body_words_match_line);
  RUN_TEST(test_header_island_matches_line);
  RUN_TEST(test_black_pair_decodes_black);
  RUN_TEST(test_island_at_clock_24);
  RUN_TEST(test_encode_row_roundtrip);
  RUN_TEST(test_flip_x);
  RUN_TEST(test_encode_row_blends);
  RUN_TEST(test_lane_line_clears_border);
  RUN_TEST(test_lane_line_clears_full_border);
  RUN_TEST(test_lane_line_clears_to_zero_width);
  RUN_TEST(test_put_packet_matches_island);
  RUN_TEST(test_lane_island_matches_hstx);
  RUN_TEST(test_finished_buffer_expected);
  RUN_TEST(test_finished_buffer_follows_hardware);
  RUN_TEST(test_finished_buffer_spurious);
  RUN_TEST(test_picture_buffers_repeat_rows);
  RUN_TEST(test_picture_buffers_blend);
  RUN_TEST(test_picture_buffers_encode_again);
  return UNITY_END();
}
