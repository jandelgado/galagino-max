#ifndef HAL_RP2350_DVI_SCANOUT_H
#define HAL_RP2350_DVI_SCANOUT_H

// The hardware half of DviVideo (dvi_video.h): serialiser, pins, DMA and
// the per-line IRQ, which asks DviVideo::line() what to send. One
// implementation per build: hstx/scanout_hstx.cpp (HAL_VIDEO_DVI_HSTX) or
// pio/scanout_pio.cpp (HAL_VIDEO_DVI_PIO).

#include <stdint.h>

namespace hal {
namespace scanout {

// serialiser, pins, line buffers, DMA chain at line 0, not started
void begin();
// the DMA IRQ on the calling core (DviVideo runs it on the emulation core)
void enableIrq();
void start();
// Halts the stream: IRQ masked and finished, DMA aborted, serialiser idle.
// The next restart() sends from line 0 with freshly built line buffers.
void stop();
void restart();
#ifdef HAL_AUDIO_DVI
// sample packets sent from an empty ring
uint32_t underruns();
#endif

} // namespace scanout
} // namespace hal

#endif // HAL_RP2350_DVI_SCANOUT_H
