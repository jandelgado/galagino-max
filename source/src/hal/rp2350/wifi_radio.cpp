// Pico 2 W radio for hal::Wifi (ASSETS_REMOTE builds, wifi_radio.h) over the
// CYW43: station on, scan, join, station off. Only between game select and
// game ctor.
//
//   main task (video core)      async_context task (video core, cyw43.h)
//   start(): station on         CYW43 driver, BTstack, lwIP input, DHCP,
//   scan(): wait until done     scan results (onScanResult)
//   join(), link(): poll        tcpip thread (video core): lwIP timers
//   stop(): station off
//
// The CYW43 and lwIP start once (cyw43Begin), shared with the Bluetooth
// pad; lwIP has no deinit, so its memory is static (lwipopts.h). The
// regulatory country is set there (GALAGINO_WIFI_COUNTRY).
#ifdef HAL_RP2350
#include "../../config.h"
#ifdef ASSETS_REMOTE
#include <stdio.h>
#include <string.h>
#include <FreeRTOS.h>
#include <pico/cyw43_arch.h>
#include "../wifi_radio.h"
#include "cyw43.h"
#include "rtos.h"
#include "time.h"

namespace hal {
namespace {

const uint32_t SCAN_POLL_MS = 20;
// the CYW43 scans all channels in ~2-3 s; a scan that never ends must not
// hang the loader
const uint32_t SCAN_TIMEOUT_MS = 6000;

// filled by the async_context task while the scan runs; static: a scan
// that timed out may still deliver results
struct ScanResults {
  const char *ssid;
  size_t ssidLength;
  WifiRadio::Ap *out;
  uint32_t count;
  uint32_t max;
};
ScanResults results;

// called per beacon/probe response, several times per AP
int onScanResult(void *env, const cyw43_ev_scan_result_t *r) {
  ScanResults *s = (ScanResults *)env;
  if (r->ssid_len != s->ssidLength || memcmp(r->ssid, s->ssid, s->ssidLength)) {
    return 0;
  }

  WifiRadio::Ap ap;
  memcpy(ap.bssid, r->bssid, sizeof(ap.bssid));
  ap.channel = (uint8_t)r->channel;
  ap.rssi = (int8_t)r->rssi;
  WifiRadio::addAp(s->out, s->count, s->max, ap);
  return 0;
}

} // namespace

bool WifiRadio::start(uint8_t *, uint32_t) {
  if (!cyw43Begin()) {
    printf("wifi: no CYW43\n");
    return false;
  }
  btScan(BtScan::PAUSED);

  cyw43_arch_enable_sta_mode();
  // no power save while downloading: it throttles the receive rate
  cyw43_wifi_pm(&cyw43_state, CYW43_NONE_PM);
  return true;
}

uint32_t WifiRadio::scan(const char *ssid, Ap *out, uint32_t max) {
  results = {ssid, strlen(ssid), out, 0, max};
  cyw43_wifi_scan_options_t options = {};  // the driver ignores the SSID filter: onScanResult filters
  const int err = cyw43_wifi_scan(&cyw43_state, &options, &results, onScanResult);
  if (err) {
    printf("wifi: scan failed %d\n", err);
    return 0;
  }

  const uint32_t start = millis();
  while (cyw43_wifi_scan_active(&cyw43_state)) {
    if (millis() - start > SCAN_TIMEOUT_MS) {
      printf("wifi: scan timeout\n");
      break;
    }
    sleepMs(SCAN_POLL_MS);
  }

  // late results must not write into the caller's list any more; the
  // callback runs under the async_context lock
  cyw43_arch_lwip_begin();
  const uint32_t count = results.count;
  results.max = 0;
  results.count = 0;
  cyw43_arch_lwip_end();
  return count;
}

// by BSSID; the driver has no channel hint (its channel argument selects the band)
bool WifiRadio::join(const char *ssid, const char *pass, const Ap &ap) {
  if (cyw43_arch_wifi_connect_bssid_async(ssid, ap.bssid, pass, CYW43_AUTH_WPA2_AES_PSK)) {
    printf("wifi: join refused\n");
    return false;
  }
  return true;
}

WifiRadio::Link WifiRadio::link() {
  const int status = cyw43_tcpip_link_status(&cyw43_state, CYW43_ITF_STA);
  if (status == CYW43_LINK_UP) {
    return Link::UP;
  }

  // CYW43_LINK_FAIL, NONET (AP not found), BADAUTH
  if (status < 0) {
    printf("wifi: join failed, link status %d\n", status);
    return Link::FAILED;
  }
  return Link::JOINING;
}

void WifiRadio::stop() {
  if (cyw43Begin()) {
    cyw43_arch_disable_sta_mode();
    btScan(BtScan::RESUMED);
  }
  printf("wifi: down, FreeRTOS heap free %u, min %u\n", (unsigned)xPortGetFreeHeapSize(),
         (unsigned)xPortGetMinimumEverFreeHeapSize());
}

} // namespace hal
#endif // ASSETS_REMOTE
#endif // HAL_RP2350
