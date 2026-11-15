#ifndef HAL_WIFI_RADIO_H
#define HAL_WIFI_RADIO_H

// hal::WifiRadio: the backend's radio, used only by hal::Wifi (wifi.cpp),
// which owns the policy (which AP, retries, the remembered AP).
//
//   wifi.cpp          start -> [scan] -> join -> poll link() -> stop
//   backend           esp/wifi_radio.cpp, rp2350/wifi_radio.cpp, host: test fake
//
// All calls from one task (the loader's), between start() and stop().

#include <stdint.h>
#include <string.h>

#if defined(HAL_ESP)
#include "esp/wifi_radio.h"
#elif defined(HAL_RP2350)
#include "rp2350/wifi_radio.h"
#elif defined(HAL_HOST)
#include "host/wifi_radio.h"
#else
#error "no hal::WifiRadio backend for this platform"
#endif

namespace hal {
namespace WifiRadio {
  struct Ap {
    uint8_t bssid[6];
    uint8_t channel;
    int8_t rssi;  // dBm
  };

  enum class Link : uint8_t {
    JOINING,  // join() sent, no IP yet
    UP,       // joined, IP from DHCP
    FAILED,   // join failed or link lost; stays until the next join()
  };

  // Driver on, station mode, regulatory country (GALAGINO_WIFI_COUNTRY), no
  // connect. heap: HEAP_BYTES, the driver's until stop() returns. False: no
  // driver; still call stop().
  bool start(uint8_t *heap, uint32_t heapBytes);
  // Blocking scan of all channels (~1.5 s, never while joined or joining).
  // Writes the APs of this SSID to out, one per BSSID, unsorted, at most max
  // (the strongest, see addAp). Returns their count.
  uint32_t scan(const char *ssid, Ap *out, uint32_t max);
  // Starts joining exactly this AP (BSSID) and returns. Result via link().
  // False: the driver refused the request.
  bool join(const char *ssid, const char *pass, const Ap &ap);
  // Polled; cheap.
  Link link();
  // Leaves, driver off. Afterwards nothing of the driver is left in the heap.
  void stop();

  // Scan helper for the backends: one entry per BSSID (the stronger reading),
  // a full list keeps the strongest max.
  inline void addAp(Ap *list, uint32_t &count, uint32_t max, const Ap &ap) {
    for (uint32_t i = 0; i < count; i++) {
      if (memcmp(list[i].bssid, ap.bssid, sizeof(ap.bssid))) {
        continue;
      }
      if (ap.rssi > list[i].rssi) {
        list[i] = ap;
      }
      return;
    }

    if (count < max) {
      list[count++] = ap;
      return;
    }
    if (!count) {
      return;  // max 0
    }

    uint32_t weakest = 0;
    for (uint32_t i = 1; i < count; i++) {
      if (list[i].rssi < list[weakest].rssi) {
        weakest = i;
      }
    }
    if (ap.rssi > list[weakest].rssi) {
      list[weakest] = ap;
    }
  }
}
} // namespace hal

#endif // HAL_WIFI_RADIO_H
