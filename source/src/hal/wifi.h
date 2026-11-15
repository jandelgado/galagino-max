#ifndef HAL_WIFI_H
#define HAL_WIFI_H

// hal::Wifi: station mode and one plain HTTP GET, for the game loader of
// remote builds. Not part of hal.h: only the loader includes it. One
// implementation (wifi.cpp) over the backend's radio (wifi_radio.h).

#include <stdint.h>
#include "wifi_radio.h"

namespace hal {

namespace Wifi {
  // driver memory the caller passes to begin()
  static constexpr uint32_t HEAP_BYTES = WifiRadio::HEAP_BYTES;

  // false: stop receiving
  typedef bool (*Receive)(void *ctx, const uint8_t *data, uint32_t length);

  // Starts the driver and, with an AP remembered from the last connect,
  // starts joining it; returns at once. heap: HEAP_BYTES, 4 byte aligned,
  // owned by the driver until down() returns. False if the driver did not
  // start; still call down().
  bool begin(const char *ssid, const char *pass, uint8_t *heap, uint32_t heapBytes);
  // Waits until joined with an IP, at most timeoutMs after begin(). Scans
  // and joins the strongest AP of the SSID when nothing is remembered or a
  // join fails. On false, still call down().
  bool up(uint32_t timeoutMs);
  // http://host[:port]/path, host an IP or a DNS name. Hands what recv()
  // delivers, in chunks of up to bufBytes, to receive until it returns
  // false or the server closes. False if the host does not resolve or the
  // request could not be sent.
  bool get(const char *url, uint8_t *buf, uint32_t bufBytes, Receive receive, void *ctx);
  // Leaves the network, driver off. The joined AP stays remembered (RAM).
  void down();
}

} // namespace hal

#endif // HAL_WIFI_H
