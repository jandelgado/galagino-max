#ifndef HAL_RP2350_DVI_TIMING_H
#define HAL_RP2350_DVI_TIMING_H

// 640x480 60 Hz (CEA-861 VIC 1) vertical timing, shared by the scanouts.
// Scanline 0 is the first blank line, the picture starts at V_BLANK.

#include <stdint.h>
#include "dvi_line.h"

namespace hal {
namespace dvi {

const uint32_t V_FRONT_PORCH = 10;
const uint32_t V_SYNC_WIDTH = 2;
const uint32_t V_BACK_PORCH = 33;
const uint32_t V_BLANK = V_FRONT_PORCH + V_SYNC_WIDTH + V_BACK_PORCH;
const uint32_t V_TOTAL = V_BLANK + OUT_LINES;
const uint32_t LINE_HZ = 25200000 / 800;  // 25.2 MHz pixel clock, 800 clocks a line

static inline bool inVsyncPulse(uint32_t scanline) {
  return scanline >= V_FRONT_PORCH && scanline < V_FRONT_PORCH + V_SYNC_WIDTH;
}

} // namespace dvi
} // namespace hal

#endif // HAL_RP2350_DVI_TIMING_H
