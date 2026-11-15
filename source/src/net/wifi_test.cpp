// WIFI_TEST firmware (dev build, remote env): boots into a WiFi loop
// instead of the menu, to debug connects without the loader around it.
// Each cycle runs the loader's sequence: begin, up, one GET, down.
//
//   DEFINES=WIFI_TEST pio run -e azdelivery-remote -t upload
#ifdef WIFI_TEST
#include <cstdio>
#include "../config.h"
#include "../emulation/arena.h"
#include "../hal/hal.h"
#include "../hal/wifi.h"
#include "wifi_test.h"

static constexpr uint32_t CONNECT_TIMEOUT_MS = 20000;  // as the loader
static constexpr uint32_t CYCLE_PAUSE_MS = 3000;
static constexpr uint32_t BUF_BYTES = 1024;

static uint32_t received;

static bool count(void *, const uint8_t *, uint32_t length) {
  received += length;
  return true;
}

static bool cycle() {
  uint8_t *heap = Arena::alloc(hal::Wifi::HEAP_BYTES, 4);
  uint8_t *buf = Arena::alloc(BUF_BYTES);  // a static buffer overflows the RP2350 RAM budget
  const uint32_t start = hal::millis();
  bool connected = hal::Wifi::begin(GALAGINO_WIFI_SSID, GALAGINO_WIFI_PASS, heap, hal::Wifi::HEAP_BYTES);
  connected = connected && hal::Wifi::up(CONNECT_TIMEOUT_MS);

  // any answer from the asset server proves the link carries data
  received = 0;
  const bool got = connected && hal::Wifi::get(GALAGINO_ASSETS_URL "/", buf, BUF_BYTES, count, nullptr);
  printf("wifitest: %s in %u ms, GET %s, %u bytes\n", connected ? "connected" : "NOT connected",
         (unsigned)(hal::millis() - start), got ? "ok" : "failed", (unsigned)received);

  hal::Wifi::down();
  Arena::reset();
  return got && received;
}

void wifiTest() {
#ifdef GALAGINO_WIFI_COUNTRY
  printf("wifitest: ssid %s, country %s\n", GALAGINO_WIFI_SSID, GALAGINO_WIFI_COUNTRY);
#else
  printf("wifitest: ssid %s, no country\n", GALAGINO_WIFI_SSID);
#endif
  uint32_t passed = 0;
  for (uint32_t n = 1;; n++) {
    passed += cycle();
    printf("wifitest: %u of %u cycles ok\n", (unsigned)passed, (unsigned)n);
    hal::sleepMs(CYCLE_PAUSE_MS);
  }
}
#endif // WIFI_TEST
