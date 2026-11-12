#include <unity.h>

#include "../../src/debug/pc_profile.h"

static const uint32_t BASE = 0x40000000;
static PcProfile profile(BASE);

void setUp(void) { profile.clear(); }
void tearDown(void) {}

struct Seen {
  uint32_t address[8];
  uint16_t hits[8];
  int n;
};

static Seen dump(void) {
  Seen s = {};
  profile.each([&s](uint32_t address, uint16_t hits) {
    if (s.n < 8) {
      s.address[s.n] = address;
      s.hits[s.n] = hits;
    }
    s.n++;
  });
  return s;
}

// PCs of one 64 byte bucket count together, under the bucket's first address
static void test_bucket_counts(void) {
  profile.add(0x400d1000);
  profile.add(0x400d103f);
  profile.add(0x400d1040);
  const Seen s = dump();
  TEST_ASSERT_EQUAL(2, s.n);
  TEST_ASSERT_EQUAL_UINT32(3, profile.samples());
  for (int i = 0; i < 2; i++) {
    TEST_ASSERT_EQUAL_UINT16(s.address[i] == 0x400d1000 ? 2 : 1, s.hits[i]);
    TEST_ASSERT_TRUE(s.address[i] == 0x400d1000 || s.address[i] == 0x400d1040);
  }
}

static void test_idle_and_outside(void) {
  profile.addIdle();
  profile.add(BASE - 4);            // below the code range
  profile.add(BASE + PcProfile::RANGE);  // above it
  TEST_ASSERT_EQUAL(0, dump().n);
  TEST_ASSERT_EQUAL_UINT32(3, profile.samples());
  TEST_ASSERT_EQUAL_UINT32(1, profile.idle());
  TEST_ASSERT_EQUAL_UINT32(2, profile.outside());
}

// more buckets than slots: the first SLOTS are kept, the rest counted
static void test_full_table_drops(void) {
  const uint32_t extra = 10;
  for (uint32_t i = 0; i < PcProfile::SLOTS + extra; i++) {
    profile.add(BASE + i * PcProfile::BUCKET_BYTES);
  }
  TEST_ASSERT_EQUAL(PcProfile::SLOTS, dump().n);
  TEST_ASSERT_EQUAL_UINT32(extra, profile.dropped());

  // a known bucket still counts
  profile.add(BASE);
  TEST_ASSERT_EQUAL_UINT32(extra, profile.dropped());
}

static void test_hits_saturate(void) {
  for (uint32_t i = 0; i < 70000; i++) {
    profile.add(BASE + 0x100);
  }
  const Seen s = dump();
  TEST_ASSERT_EQUAL(1, s.n);
  TEST_ASSERT_EQUAL_UINT16(UINT16_MAX, s.hits[0]);
  TEST_ASSERT_EQUAL_UINT32(70000, profile.samples());
}

static void test_clear(void) {
  profile.add(BASE + 0x100);
  profile.addIdle();
  profile.clear();
  TEST_ASSERT_EQUAL(0, dump().n);
  TEST_ASSERT_EQUAL_UINT32(0, profile.samples());
  TEST_ASSERT_EQUAL_UINT32(0, profile.idle());
}

int main(int, char **) {
  UNITY_BEGIN();
  RUN_TEST(test_bucket_counts);
  RUN_TEST(test_idle_and_outside);
  RUN_TEST(test_full_table_drops);
  RUN_TEST(test_hits_saturate);
  RUN_TEST(test_clear);
  return UNITY_END();
}
