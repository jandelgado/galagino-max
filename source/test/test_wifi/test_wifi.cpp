// hal::Wifi join policy (src/hal/wifi.cpp) over a fake radio: strongest AP
// first, remembered AP without a scan, fallbacks on failed joins.
#define ASSETS_REMOTE
#include <cstring>
#include <vector>
#include <unity.h>
#include "../../src/hal/wifi.cpp"

using hal::WifiRadio::Ap;
using hal::WifiRadio::Link;

static const char SSID[] = "mesh";
static const uint32_t TIMEOUT_MS = 20000;
static const uint64_t SCAN_US = 8000000;  // each fake scan: 8 s of the fake clock (few real 1 s pauses)
static const uint64_t POLL_US = 100000;   // each link() poll: 100 ms

// one AP in the air and how a join to it ends
struct Bss {
  Ap ap;
  Link outcome;
};

static std::vector<Bss> air;
static std::vector<Ap> joinLog;
static uint32_t scans;
static Link state;

static Ap makeAp(uint8_t id, uint8_t channel, int8_t rssi) {
  Ap ap = {{0x7a, 0x9a, 0x18, 0, 0, id}, channel, rssi};
  return ap;
}

static const Ap FAR = makeAp(1, 2, -88);
static const Ap NEAR = makeAp(2, 6, -35);
static const Ap MID = makeAp(3, 11, -60);

namespace hal {
namespace WifiRadio {

bool start(uint8_t *, uint32_t) { return true; }

uint32_t scan(const char *ssid, Ap *out, uint32_t max) {
  TEST_ASSERT_EQUAL_STRING(SSID, ssid);
  scans++;
  host::advanceMicros(SCAN_US);
  uint32_t count = 0;
  for (const Bss &b : air) {
    addAp(out, count, max, b.ap);
  }
  return count;
}

bool join(const char *, const char *, const Ap &ap) {
  joinLog.push_back(ap);
  state = Link::FAILED;  // not in the air
  for (const Bss &b : air) {
    if (!memcmp(b.ap.bssid, ap.bssid, sizeof(ap.bssid))) {
      state = b.outcome;
    }
  }
  return true;
}

Link link() {
  host::advanceMicros(POLL_US);
  return state;
}

void stop() { }

} // namespace WifiRadio
} // namespace hal

void setUp(void) {
  air.clear();
  joinLog.clear();
  scans = 0;
  state = Link::FAILED;
  hal::haveRemembered = false;
  hal::host::setMicros(0);
}

void tearDown(void) {}

static bool connect() {
  joinLog.clear();
  scans = 0;
  uint8_t heap[4];
  const bool ok = hal::Wifi::begin(SSID, "pass", heap, sizeof(heap)) && hal::Wifi::up(TIMEOUT_MS);
  hal::Wifi::down();
  return ok;
}

static void assertAp(const Ap &expected, const Ap &actual) {
  TEST_ASSERT_EQUAL_UINT8_ARRAY(expected.bssid, actual.bssid, sizeof(expected.bssid));
}

static void test_first_join_takes_strongest(void) {
  air = {{FAR, Link::UP}, {NEAR, Link::UP}, {MID, Link::UP}};
  TEST_ASSERT_TRUE(connect());
  TEST_ASSERT_EQUAL_UINT32(1, scans);
  TEST_ASSERT_EQUAL_UINT32(1, joinLog.size());
  assertAp(NEAR, joinLog[0]);
}

static void test_rejoin_skips_scan(void) {
  air = {{FAR, Link::UP}, {NEAR, Link::UP}};
  TEST_ASSERT_TRUE(connect());
  TEST_ASSERT_TRUE(connect());
  TEST_ASSERT_EQUAL_UINT32(0, scans);
  TEST_ASSERT_EQUAL_UINT32(1, joinLog.size());
  assertAp(NEAR, joinLog[0]);
}

static void test_failed_remembered_ap_is_forgotten(void) {
  air = {{NEAR, Link::UP}, {MID, Link::UP}};
  TEST_ASSERT_TRUE(connect());

  // NEAR breaks: the remembered join fails, the scan's strongest (NEAR
  // again) fails, MID comes up and is remembered
  air[0].outcome = Link::FAILED;
  TEST_ASSERT_TRUE(connect());
  TEST_ASSERT_EQUAL_UINT32(1, scans);
  TEST_ASSERT_EQUAL_UINT32(3, joinLog.size());
  assertAp(NEAR, joinLog[0]);
  assertAp(NEAR, joinLog[1]);
  assertAp(MID, joinLog[2]);

  TEST_ASSERT_TRUE(connect());
  TEST_ASSERT_EQUAL_UINT32(0, scans);
  assertAp(MID, joinLog[0]);
}

static void test_failed_join_tries_next_strongest(void) {
  air = {{FAR, Link::UP}, {NEAR, Link::FAILED}, {MID, Link::UP}};
  TEST_ASSERT_TRUE(connect());
  TEST_ASSERT_EQUAL_UINT32(2, joinLog.size());
  assertAp(NEAR, joinLog[0]);
  assertAp(MID, joinLog[1]);
}

static void test_all_joins_failing_scans_again(void) {
  air = {{NEAR, Link::FAILED}, {MID, Link::FAILED}};
  TEST_ASSERT_FALSE(connect());
  TEST_ASSERT_TRUE(scans >= 2);
  TEST_ASSERT_FALSE(hal::haveRemembered);
}

static void test_no_ap_times_out(void) {
  TEST_ASSERT_FALSE(connect());
  TEST_ASSERT_TRUE(scans >= 1);
  TEST_ASSERT_EQUAL_UINT32(0, joinLog.size());
}

static void test_add_ap_keeps_stronger_reading(void) {
  Ap list[2];
  uint32_t count = 0;
  hal::WifiRadio::addAp(list, count, 2, makeAp(2, 6, -50));
  hal::WifiRadio::addAp(list, count, 2, makeAp(2, 6, -40));
  hal::WifiRadio::addAp(list, count, 2, makeAp(2, 6, -70));
  TEST_ASSERT_EQUAL_UINT32(1, count);
  TEST_ASSERT_EQUAL_INT8(-40, list[0].rssi);
}

static void test_add_ap_full_list_keeps_strongest(void) {
  Ap list[2];
  uint32_t count = 0;
  hal::WifiRadio::addAp(list, count, 2, FAR);
  hal::WifiRadio::addAp(list, count, 2, MID);
  hal::WifiRadio::addAp(list, count, 2, NEAR);
  TEST_ASSERT_EQUAL_UINT32(2, count);
  TEST_ASSERT_TRUE(list[0].rssi != FAR.rssi && list[1].rssi != FAR.rssi);

  uint32_t none = 0;  // max 0: nothing kept, list untouched
  hal::WifiRadio::addAp(list, none, 0, FAR);
  TEST_ASSERT_EQUAL_UINT32(0, none);
}

int main(int, char **) {
  UNITY_BEGIN();
  RUN_TEST(test_first_join_takes_strongest);
  RUN_TEST(test_rejoin_skips_scan);
  RUN_TEST(test_failed_remembered_ap_is_forgotten);
  RUN_TEST(test_failed_join_tries_next_strongest);
  RUN_TEST(test_all_joins_failing_scans_again);
  RUN_TEST(test_no_ap_times_out);
  RUN_TEST(test_add_ap_keeps_stronger_reading);
  RUN_TEST(test_add_ap_full_list_keeps_strongest);
  return UNITY_END();
}
