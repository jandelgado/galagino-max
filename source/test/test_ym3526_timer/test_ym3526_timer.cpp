#include <unity.h>

#include "../../src/emulation/fm_common.cpp"
#include "../../src/emulation/ym3526.cpp"
#include "../../src/emulation/ym3526fm.cpp"

void setUp(void) {}
void tearDown(void) {}

static const uint32_t CYCLES_PER_TICK = 72;
static const uint8_t T1 = 0x40;
static const uint8_t T2 = 0x20;
static const uint8_t IRQ = 0x80;
static const uint8_t START_T1 = 0x01;
static const uint8_t START_T2 = 0x02;
static const uint8_t MASK_T1 = 0x40;
static const uint8_t MASK_T2 = 0x20;
static const uint8_t IRQ_RESET = 0x80;

static void wr(Ym3526 &y, uint8_t reg, uint8_t v) {
  y.writeAddress(reg);
  y.writeData(v);
}

// timer 1: (1024 - 4 * reg02) native ticks, flag and IRQ at the overflow
void test_timer1_period(void) {
  Ym3526 y(nullptr);
  y.reset();
  wr(y, 0x02, 0x00);
  wr(y, 0x04, START_T1);
  y.tick(1024 * CYCLES_PER_TICK - 1);
  TEST_ASSERT_EQUAL_HEX8(0x06, y.readStatus());
  TEST_ASSERT_FALSE(y.irq());
  y.tick(1);
  TEST_ASSERT_EQUAL_HEX8(IRQ | T1 | 0x06, y.readStatus());
  TEST_ASSERT_TRUE(y.irq());
}

// timer 2: 16 * (256 - reg03) native ticks
void test_timer2_period(void) {
  Ym3526 y(nullptr);
  y.reset();
  wr(y, 0x03, 0xf0);
  wr(y, 0x04, START_T2);
  y.tick(16 * 16 * CYCLES_PER_TICK - 1);
  TEST_ASSERT_FALSE(y.irq());
  y.tick(1);
  TEST_ASSERT_EQUAL_HEX8(IRQ | T2 | 0x06, y.readStatus());
}

// timer 2's x16 divider runs free: a start shortens its first period by
// the divider phase (ymfm update_timer, -(total_clocks & 15))
void test_timer2_free_divider(void) {
  Ym3526 y(nullptr);
  y.reset();
  y.tick(5 * CYCLES_PER_TICK);
  wr(y, 0x03, 0xf0);
  wr(y, 0x04, START_T2);
  TEST_ASSERT_EQUAL_UINT32((16 * 16 - 5) * CYCLES_PER_TICK, y.cyclesToIrq());
}

// reg02 written while timer 1 runs: the running period stays, the reload
// after the overflow takes the new value
void test_timer_reload_running(void) {
  Ym3526 y(nullptr);
  y.reset();
  wr(y, 0x02, 0x00);
  wr(y, 0x04, START_T1);
  y.tick(100);
  wr(y, 0x02, 0xff); // 4 ticks
  wr(y, 0x04, START_T1);
  TEST_ASSERT_EQUAL_UINT32(1024 * CYCLES_PER_TICK - 100, y.cyclesToIrq());
  y.tick(1024 * CYCLES_PER_TICK - 100);
  TEST_ASSERT_TRUE(y.irq());
  TEST_ASSERT_EQUAL_UINT32(4 * CYCLES_PER_TICK, y.cyclesToIrq());
}

// T1 masked, T2 unmasked: T1's overflow is hidden and raises no IRQ; an
// IRQ reset clears T2's flag and the IRQ, both timers keep running
void test_irq_reset_and_mask(void) {
  Ym3526 y(nullptr);
  y.reset();
  wr(y, 0x02, 0xff); // 4 ticks
  wr(y, 0x03, 0xff); // 16 ticks
  wr(y, 0x04, MASK_T1 | START_T1 | START_T2);
  y.tick(4 * CYCLES_PER_TICK);
  TEST_ASSERT_EQUAL_HEX8(0x06, y.readStatus());
  TEST_ASSERT_FALSE(y.irq());

  y.tick(12 * CYCLES_PER_TICK);
  TEST_ASSERT_EQUAL_HEX8(IRQ | T2 | 0x06, y.readStatus());
  wr(y, 0x04, IRQ_RESET);
  TEST_ASSERT_EQUAL_HEX8(0x06, y.readStatus());
  TEST_ASSERT_FALSE(y.irq());

  y.tick(16 * CYCLES_PER_TICK);
  TEST_ASSERT_TRUE(y.irq());
}

// a mask bit also clears its flag, and the IRQ with it
void test_mask_clears_flag(void) {
  Ym3526 y(nullptr);
  y.reset();
  wr(y, 0x03, 0xff);
  wr(y, 0x04, START_T2);
  y.tick(16 * CYCLES_PER_TICK);
  TEST_ASSERT_TRUE(y.irq());
  wr(y, 0x04, MASK_T2 | START_T2);
  TEST_ASSERT_EQUAL_HEX8(0x06, y.readStatus());
  TEST_ASSERT_FALSE(y.irq());
}

void test_status_bits_06(void) {
  Ym3526 y(nullptr);
  y.reset();
  TEST_ASSERT_EQUAL_HEX8(0x06, y.readStatus());
}

// cycles to the next unmasked overflow; none running or all masked: UINT32_MAX
void test_cycles_to_irq(void) {
  Ym3526 y(nullptr);
  y.reset();
  TEST_ASSERT_EQUAL_UINT32(UINT32_MAX, y.cyclesToIrq());
  wr(y, 0x02, 0x80); // 512 ticks
  wr(y, 0x03, 0xfe); // 32 ticks
  wr(y, 0x04, MASK_T2 | START_T1 | START_T2);
  TEST_ASSERT_EQUAL_UINT32(512 * CYCLES_PER_TICK, y.cyclesToIrq());
  y.tick(500 * CYCLES_PER_TICK);
  TEST_ASSERT_EQUAL_UINT32(12 * CYCLES_PER_TICK, y.cyclesToIrq());
  wr(y, 0x04, MASK_T1 | MASK_T2 | START_T1 | START_T2);
  TEST_ASSERT_EQUAL_UINT32(UINT32_MAX, y.cyclesToIrq());
}

// synth registers reach the Ym3526Fm ring, timer registers do not
void test_synth_writes_forwarded(void) {
  static Ym3526Fm fm;
  fm.reset();
  Ym3526 y(&fm);
  y.reset();
  for (int i = 0; i < Ym3526Fm::RING_SIZE - 2; i++) {
    wr(y, 0x04, 0x00);
    wr(y, 0x02, 0x10);
  }
  TEST_ASSERT_EQUAL_UINT16(0, fm.dropped());
  for (int i = 0; i < Ym3526Fm::RING_SIZE; i++) {
    wr(y, 0xa0, 0x44);
  }
  TEST_ASSERT_EQUAL_UINT16(1, fm.dropped());
}

int main(int, char **) {
  UNITY_BEGIN();
  RUN_TEST(test_timer1_period);
  RUN_TEST(test_timer2_period);
  RUN_TEST(test_timer2_free_divider);
  RUN_TEST(test_timer_reload_running);
  RUN_TEST(test_irq_reset_and_mask);
  RUN_TEST(test_mask_clears_flag);
  RUN_TEST(test_status_bits_06);
  RUN_TEST(test_cycles_to_irq);
  RUN_TEST(test_synth_writes_forwarded);
  return UNITY_END();
}
