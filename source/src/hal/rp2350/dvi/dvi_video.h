#ifndef HAL_RP2350_DVI_VIDEO_H
#define HAL_RP2350_DVI_VIDEO_H

// DVI (HDMI connector), 640x480 at 60 Hz, over the RP2350's HSTX or PIO
// (dvi/scanout.h, one per build). Submitted
// strips go to a 256 x 288 framebuffer; the scanout IRQ builds each output
// line from it (dvi_line.h). A TV has no picture memory of its own: without
// the framebuffer every strip would have to beat the beam, and slow frames
// (many sprites) showed black lines. The scanout is the frame clock, the
// render follows the beam one pass behind: submit() overwrites a strip once
// the current pass has read it, the next pass shows it, so a slow render
// does not tear. DVI_ROTATE does: every line reads all rows.
//
//   main task (video core)                DMA IRQ (emulation core, scanout)
//   renderRow -> submit() --framebuffer--> line(): row, lineDone(): beam
//   submit(): wait for the beam      <--  beam position (rows read)
//   endFrame(): wait for strip 0     <--  wake as strip 0 is read
//
// With HAL_AUDIO_DVI the stream is HDMI: every line carries a data island
// (island_schedule.h), the IRQ sends audio packets from audio_dvi.h's ring.
//
// SDK calls are out of line (dvi_video.cpp, see time.h).

#include <stdint.h>
#include "../../../config.h"
#include "../../video_width.h"
#include "dvi_line.h"

namespace hal {

class DviVideo {
public:
  // game pixels available: the whole screen at 1x, half of it at 2x
  // (rows scale 1.5x at least: 480 / 1.5 = 320), rotated 480 x 640 halved
  enum : uint16_t {
    CANVAS_W = DVI_ROTATE ? 240 : DVI_SCALE == 1 ? 640 : 320,
    CANVAS_H = DVI_SCALE == 1 ? 480 : 320
  };
  // widest strip
  enum : uint16_t { MAX_WIDTH = VIDEO_MAX_WIDTH };

  void begin();
  // framebuffer mode, picture `width` x 288 scaled (leaves native mode)
  void setViewport(uint16_t width) {
    if (native_mode) {
      switchMode(false);
    }
    viewport_width = width;
  }

  // Native mode: picture `width` (even, <= 640) x 480 at 1x, centered. The
  // video core races the beam: strips of 8 rows go into a ring of
  // dvi::RING_SLOTS in the framebuffer memory; a strip the beam reaches
  // before it was written is sent black. Per screen: NATIVE_STRIPS x
  // (nativeStrip(), render, nativeSubmit()); endFrame() returns at once.
  static const uint32_t NATIVE_STRIPS = dvi::NATIVE_STRIPS;
  void setNative(uint16_t width);
  // ring slot of the screen's next strip (row stride = width), once the
  // beam has read the strip that used it before
  uint16_t *nativeStrip();
  void nativeSubmit();
  // lines sent black since begin()
  uint32_t nativeMisses() const;
  void flip(char flipY, char flipX);
  void flipReset(char, char) { flip(0, 0); }

  // Machines ask for half rate where an SPI panel is too slow for them.
  // Here they all render a full screen per scanout: 60 Hz, no frame skipped.
  void setHalfRate(bool) {}
  // 1.5x rows: blend (true) or repeat. HSTX has the time and always blends.
  void setRowBlend(bool blend) { row_blend = blend; }
  uint8_t screenParts() const { return 1; }

  // Scan order is top to bottom: a flipY screen renders its last strip first,
  // so rendering follows the beam.
  uint8_t stripIndex(uint8_t i) const {
    return flip_y == dvi::Mirror::ON ? STRIPS - 1 - i : i;
  }

  // Copies the strip into the framebuffer once the current pass has read
  // its rows.
  void submit(const uint16_t *strip, uint32_t pixels);
  // Returns once the next pass has read strip 0; the next strip is the top
  // one again.
  void endFrame(uint8_t part, uint32_t frameStartUs);

  // For the scanout IRQ: what active line `active` (0 .. 479) shows. BORDER:
  // black. PICTURE: framebuffer row `a`, blended with `b` by `q` (2x, see
  // dvi::line2x), mirrored by `flip`. NATIVE: ring row `a` at 1x. LATE:
  // native strip not written yet, black. `width` pixels; lineDone() once
  // the pixels are copied, so the video core may reuse the rows.
  // DVI_ROTATE: PICTURE is one framebuffer column as a row of 288 pixels
  // (`a` == `b`, `q` 0, no flip), `row` 288 on the last picture line, else 0.
  struct Line {
    enum class Kind : uint8_t { BORDER, PICTURE, NATIVE, LATE };
    Kind kind;
    dvi::Mirror flip;
    uint16_t width;
    uint16_t row;  // PICTURE: framebuffer row of `a`
    uint32_t q;
    const uint16_t *a;
    const uint16_t *b;
  };
  static Line line(uint32_t active);
  static void lineDone(const Line &l, uint32_t active);
  // after the last line of a frame
  static void frameDone();

private:
  static const uint8_t STRIPS = 36;

  // task on the emulation core: the IRQs run there
  static void enableIrqs(void *);
  // restarts the scanout after the DMA chain lost its framing
  void resync();
  // resyncs a scanout running over MAX_FPS (endFrame, both modes)
  void checkScanRate();
  // resync into framebuffer or native mode
  void switchMode(bool native);

  volatile uint16_t viewport_width = 224;
  volatile bool native_mode = false;
  uint16_t native_width = 0;
  uint32_t native_strip = 0; // strip number nativeStrip() hands out first
  uint8_t native_count = 0;  // strips of the current screen
  dvi::Mirror flip_x = dvi::Mirror::OFF;
  dvi::Mirror flip_y = dvi::Mirror::OFF;
  volatile bool row_blend = false;
  uint8_t written = 0;  // strips of the current screen
};

} // namespace hal

#endif // HAL_RP2350_DVI_VIDEO_H
