#ifndef HAL_ESP_WIFI_RADIO_H
#define HAL_ESP_WIFI_RADIO_H

#include <stdint.h>

namespace hal {

// See wifi_radio.cpp. Built only with ASSETS_REMOTE (needs -Wl,--wrap=free).
namespace WifiRadio {
  // Driver heap and task stacks: driver peak ~33.5 KB + WiFi task stack +
  // TCB, plus RX buffering while flash writes slow the receiver (peak
  // 47.2 KB measured at 48 KB).
  static constexpr uint32_t HEAP_BYTES = 65536;
}

} // namespace hal

#endif // HAL_ESP_WIFI_RADIO_H
