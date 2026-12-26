#ifndef HAL_VIDEO_WIDTH_H
#define HAL_VIDEO_WIDTH_H

// Widest strip a machine may render (renderWidth()), a property of the video
// backend: hal::Video::MAX_WIDTH. Machines read it here, without the backend
// headers (SDK); main.cpp asserts both agree.

#include <stdint.h>
#include "../config.h"

namespace hal {
// rotated: 2 x 256 columns exceed the 480 output lines
#if (defined(HAL_VIDEO_DVI_HSTX) || defined(HAL_VIDEO_DVI_PIO)) && !DVI_ROTATE
constexpr uint16_t VIDEO_MAX_WIDTH = 256;
#else
constexpr uint16_t VIDEO_MAX_WIDTH = 240;
#endif
constexpr uint16_t VIDEO_NATIVE_W = 640, VIDEO_NATIVE_H = 480;
#if defined(HAL_VIDEO_DVI_HSTX) && !DVI_ROTATE
// native scanout (vector games): the HDMI raster 1:1, see DviVideo::setNative.
// Not over PIO: the 1x encode costs 10.4 ms of IRQ time a frame.
#define HAL_VIDEO_NATIVE 1
#endif

// Output width of a game `native` columns wide: all of them where they fit,
// else the game's own crop or scale to `fit` columns.
constexpr uint16_t fitWidth(uint16_t native, uint16_t fit, uint16_t max = VIDEO_MAX_WIDTH) {
  return max >= native ? native : fit;
}
}

#endif // HAL_VIDEO_WIDTH_H
