#ifndef HAL_HOST_WIFI_RADIO_H
#define HAL_HOST_WIFI_RADIO_H

#include <stdint.h>

namespace hal {

// No radio on the host: a native test that includes ../wifi.cpp defines the
// WifiRadio functions as its fake.
namespace WifiRadio {
  static constexpr uint32_t HEAP_BYTES = 65536;
}

} // namespace hal

#endif // HAL_HOST_WIFI_RADIO_H
