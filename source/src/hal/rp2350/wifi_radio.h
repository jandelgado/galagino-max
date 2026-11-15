#ifndef HAL_RP2350_WIFI_RADIO_H
#define HAL_RP2350_WIFI_RADIO_H

#include <stdint.h>

namespace hal {

// See wifi_radio.cpp. Pico 2 W remote builds only (CYW43, lwIP).
namespace WifiRadio {
  // lwIP memory is static (lwipopts.h): the caller's heap stays unused
  static constexpr uint32_t HEAP_BYTES = 4;
}

} // namespace hal

#endif // HAL_RP2350_WIFI_RADIO_H
