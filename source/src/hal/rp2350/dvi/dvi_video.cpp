// DVI framebuffer, beam follow and native strip ring, shared by the HSTX and
// PIO scanouts (dvi/scanout.h).
#ifdef HAL_RP2350
#include "../../../config.h"  // the board profile selects the backend
#if defined(HAL_VIDEO_DVI_HSTX) || defined(HAL_VIDEO_DVI_PIO)
#include "dvi_video.h"
#include "../../video_width.h"
#include <stdio.h>
#include <string.h>
#include <FreeRTOS.h>
#include <semphr.h>
#include <hardware/irq.h>
#include <hardware/structs/nvic.h>
#include <hardware/sync.h>
#include <pico/time.h>
#include "../../hal_attr.h"
#include "../rtos.h"
#include "scanout.h"

namespace hal {

namespace {

// Picture placement: 288 source rows, 1x or scaled (dvi_line.h)
const uint32_t SRC_ROWS = 36 * 8;
const uint32_t PIC_LINES = DVI_SCALE == 1 ? SRC_ROWS : dvi::scaledLines(SRC_ROWS);
const uint32_t PIC_TOP = (dvi::OUT_LINES - PIC_LINES) / 2;

// Source picture, RGB565 in SPI byte order (line builders swap), rows in
// scan order (flips applied).
// row stride; 256 also rotated, the native strip ring needs the room
const uint32_t SRC_WIDTH = 256;
uint16_t frame[SRC_ROWS][SRC_WIDTH];

#if DVI_ROTATE
// Rotated: two output lines show one framebuffer column, copied here as a row
// for the line builders. Two buffers by column parity: the PIO scanout does
// not encode a row again whose pointer repeats on the next line.
const dvi::Turn TURN = DVI_ROTATE == 90 ? dvi::Turn::CW : dvi::Turn::CCW;
uint16_t column_buf[2][SRC_ROWS];
#endif

// Native mode: `frame` holds the strip ring (dvi_line.h). slot_tag[slot] =
// the strip written there last; the IRQ sends a line only from its own
// strip, else black.
static_assert(dvi::RING_SLOTS * dvi::NATIVE_STRIP_ROWS * VIDEO_NATIVE_W <= SRC_ROWS * SRC_WIDTH,
              "native ring does not fit the framebuffer");
static_assert(dvi::NATIVE_ROWS == VIDEO_NATIVE_H, "native rows differ from the HAL raster");
// native_rows: lines built since the switch (IRQ). Wraps after ~41 h in one
// native session: rows misalign until the next resync, never stale pixels.
volatile uint32_t native_rows;
volatile uint32_t slot_tag[dvi::RING_SLOTS];
const uint32_t NO_STRIP = 0xffffffffu;
volatile uint32_t native_misses; // lines sent black: strip late
int8_t pending_mode = -1;        // switchMode: native_mode after the resync
uint16_t pending_width;          // setNative: native_width after the resync
#ifdef DEBUG_TIMING
uint32_t native_late;            // strips submitted after the beam built their first row
uint32_t native_wait_us;         // video core time spent waiting for a free slot
uint32_t native_frame_start_us, native_frame_max_us;
#endif

// The DMA IRQ has the highest priority: a late requeue makes a channel
// replay a stale buffer, the stream loses its framing and stays garbled
// (about 160 frames/s, no picture). At that priority it may not call
// FreeRTOS, so it pends wake_irq, a low priority IRQ that gives the semaphore.
DviVideo *self;
SemaphoreHandle_t wake;          // given as the beam reads strip 0
int wake_irq;
volatile uint32_t scan_frames;   // vblanks so far

// The IRQs run on the emulation core: the line builds (~3 ms a frame) would
// take the video core's render time, the emulation core has time to spare.
SemaphoreHandle_t irqs_ready;

// Scanout watchdog (endFrame, nativeStrip): no beam progress for STALL_MS, or
// more than MAX_FPS frames per second, means the DMA chain lost its framing.
const uint32_t STALL_MS = 100;
const uint32_t MAX_FPS = 75;
uint32_t rate_start_us;
uint32_t rate_start_frames;
uint32_t resyncs;

// The render follows the beam: it overwrites a strip only once the current
// pass has read it, the next pass shows it. Every row gets a whole frame
// between write and read, so a slow render never tears (rendering ahead of
// the beam from vblank tore from mid screen on, 1943 at 1x in nearly every
// heavy frame). Cost: one frame of latency.
// Not with DVI_ROTATE: see lineDone().
//
// Beam position: pass number * PASS_SPAN + source rows read in that pass.
// PASS_SPAN is a power of two, so the position wraps cleanly at 2^32.
const uint32_t STRIP_ROWS = SRC_ROWS / 36;
const uint32_t PASS_SPAN = 512;
volatile uint32_t beam;
uint32_t pass_base;    // beam at the start of the current pass (IRQ)
uint32_t pass_rows;    // rows the current pass read (IRQ)
uint32_t render_base;  // pass_base of the pass the screen's render follows
uint32_t render_start_us;

HAL_FAST_CODE void signalWake() {
  nvic_hw->ispr[wake_irq / 32] = 1u << (wake_irq % 32);
}

void wakeIrq() {
  BaseType_t woken = pdFALSE;
  xSemaphoreGiveFromISR(wake, &woken);
  portYIELD_FROM_ISR(woken);
}

} // namespace

void DviVideo::flip(char flipY, char flipX) {
  const dvi::Orientation o = dvi::orientation(flipY, flipX);
  flip_x = o.x;
  flip_y = o.y;
}

void DviVideo::submit(const uint16_t *strip, uint32_t pixels) {
  if (written >= STRIPS) {
    return;
  }

  // the screen follows the pass the beam is in (endFrame returns once it
  // read the first strip)
  if (written == 0) {
    render_base = dvi::passBase(beam, PASS_SPAN);
    render_start_us = time_us_32();
  }

  // wait until that pass has read the strip's rows; a stalled scanout
  // (endFrame resyncs it) holds the screen up only once
  const uint32_t read = render_base + (written + 1) * STRIP_ROWS;
  while ((int32_t)(beam - read) < 0 && time_us_32() - render_start_us < STALL_MS * 1000) {
  }

  // machines pack the strip at its width; framebuffer rows are SRC_WIDTH wide
  const uint32_t lines = SRC_ROWS / STRIPS;
  const uint32_t width = pixels / lines;
  for (uint32_t line = 0; line < lines; line++) {
    memcpy(frame[dvi::frameRow(written, line, flip_y)], strip + line * width, width * sizeof(uint16_t));
  }
  written++;
}

void DviVideo::endFrame(uint8_t, uint32_t) {
  // native: nativeStrip() paces the screens
  if (native_mode) {
#ifdef DEBUG_TIMING
    static uint32_t last_us;
    if (time_us_32() - last_us > 1000000) {
      printf("DVI: native misses %u late strips %u, frame max %u us, slot wait %u us/s\n",
             (unsigned)native_misses, (unsigned)native_late, (unsigned)native_frame_max_us,
             (unsigned)native_wait_us);
      native_frame_max_us = 0;
      native_wait_us = 0;
      last_us = time_us_32();
    }
#endif
    checkScanRate();
    return;
  }

  // next screen: once the pass after this screen's one read the first strip
  const uint32_t target = render_base + PASS_SPAN + STRIP_ROWS;
  const uint32_t start = time_us_32();
  while ((int32_t)(beam - target) < 0) {
    if (time_us_32() - start > STALL_MS * 1000) {
      resync();
      break;
    }
    xSemaphoreTake(wake, 1);
  }

  checkScanRate();
  written = 0;
}

// over-rate: the stream lost its framing (see wake_irq). The window grows
// past 1 s while a game loads.
void DviVideo::checkScanRate() {
  const uint32_t now = time_us_32();
#ifdef DVI_TEST_RESYNC_MS
  // test hook: exercise the scanout stop/restart path on a running stream
  static uint32_t test_us;
  if (now - test_us >= DVI_TEST_RESYNC_MS * 1000u) {
    test_us = now;
    resync();
  }
#endif
  if (now - rate_start_us >= 1000000) {
    if (dvi::overRate(scan_frames - rate_start_frames, now - rate_start_us, MAX_FPS)) {
      resync();
    }
#if defined(HAL_AUDIO_DVI) && defined(DEBUG_TIMING)
    static uint32_t reported;
    if (scanout::underruns() != reported) {
      reported = scanout::underruns();
      printf("HDMI: audio underruns %u\n", (unsigned)reported);
    }
#endif
    rate_start_us = time_us_32();
    rate_start_frames = scan_frames;
  }
}

// What active line `active` shows: a framebuffer row (scaled), a native
// ring row, or black.
DviVideo::Line HAL_FAST_CODE DviVideo::line(uint32_t active) {
  Line l = {Line::Kind::BORDER, dvi::Mirror::OFF, 0, 0, 0, nullptr, nullptr};
  if (self->native_mode) {
    const uint32_t row = native_rows;
    const uint32_t strip = row / dvi::NATIVE_STRIP_ROWS;
    const uint32_t slot = dvi::ringSlot(strip);
    if (!dvi::stripReady(slot_tag[slot], strip)) {
      l.kind = Line::Kind::LATE;
      return l;
    }
    l.kind = Line::Kind::NATIVE;
    l.width = self->native_width;
    l.a = &frame[0][0] + (slot * dvi::NATIVE_STRIP_ROWS + row % dvi::NATIVE_STRIP_ROWS) * l.width;
    l.b = l.a;
    return l;
  }
#if DVI_ROTATE
  // picture line `at`, 2 per game column; above the picture it wraps
  const uint32_t width = self->viewport_width;
  const uint32_t at = active - (dvi::OUT_LINES / 2 - width);
  if (at >= 2 * width) {
    return l;
  }
  const uint32_t k = at / 2;
  uint16_t *column = column_buf[k & 1];
  if ((at & 1) == 0) {
    dvi::gatherColumn(&frame[0][0], SRC_WIDTH, SRC_ROWS,
                      dvi::rotatedColumn(k, width, self->flip_x, TURN), TURN, column);
  }
  l.kind = Line::Kind::PICTURE;
  l.width = SRC_ROWS;
  l.row = at == 2 * width - 1 ? SRC_ROWS : 0;
  l.a = column;
  l.b = column;
  return l;
#else
  if (active < PIC_TOP || active >= PIC_TOP + PIC_LINES) {
    return l;
  }

  uint32_t q = 0;
  const uint32_t row = DVI_SCALE == 1 ? active - PIC_TOP : dvi::scaleRow(active - PIC_TOP, SRC_ROWS, PIC_LINES, &q);
#ifdef HAL_VIDEO_DVI_PIO
  if (!self->row_blend) {
    q = 0;
  }
#endif
  l.kind = Line::Kind::PICTURE;
  l.flip = self->flip_x;
  l.width = self->viewport_width;
  l.row = (uint16_t)row;
  l.q = q;
  l.a = frame[row];
  l.b = q ? frame[row + 1] : l.a;
  return l;
#endif
}

// Advances the beam past a line whose pixels are copied.
void HAL_FAST_CODE DviVideo::lineDone(const Line &l, uint32_t active) {
  if (l.kind == Line::Kind::BORDER) {
    return;
  }
  if (l.kind == Line::Kind::LATE) {
    native_misses = native_misses + 1;
    native_rows = native_rows + 1;
    return;
  }
  if (l.kind == Line::Kind::NATIVE) {
    // counted after the copy: slotFree() hands the slot to the video core
    __dmb();
    native_rows = native_rows + 1;
    return;
  }

#if DVI_ROTATE
  // every picture line reads all rows: they count as read with the last one.
  // The render starts there and tears where the next pass overtakes it.
  const uint32_t done = l.row;
  if (done == 0) {
    return;
  }
#else
  // rows this pass no longer reads (2x: the next line may read `row` again);
  // endFrame waits for the first strip
  const uint32_t done = active == PIC_TOP + PIC_LINES - 1 ? SRC_ROWS : (DVI_SCALE == 1 ? l.row + 1u : l.row);
#endif
  const bool firstStrip = pass_rows < STRIP_ROWS && done >= STRIP_ROWS;
  pass_rows = done;
  beam = pass_base + done;
  if (firstStrip) {
    signalWake();
  }
  if (done == SRC_ROWS) {
    pass_base += PASS_SPAN;
    pass_rows = 0;
  }
}

void HAL_FAST_CODE DviVideo::frameDone() {
  scan_frames = scan_frames + 1;
}

// a new width readdresses the ring: set while the resync holds the IRQ
void DviVideo::setNative(uint16_t width) {
  if (native_mode && width == native_width) {
    return;
  }
  pending_width = width;
  switchMode(true);
}

void DviVideo::switchMode(bool native) {
  pending_mode = native ? 1 : 0;
  resync();
}

uint16_t *DviVideo::nativeStrip() {
  if (native_count == 0) {
    native_strip = dvi::firstStrip(native_rows);
#ifdef DEBUG_TIMING
    native_frame_start_us = time_us_32();
#endif
  }
  const uint32_t strip = native_strip + native_count;

  // a stalled scanout holds the screen up only once
  const uint32_t start = time_us_32();
  while (!dvi::slotFree(strip, native_rows)) {
    if (time_us_32() - start > STALL_MS * 1000) {
      resync();
      break;
    }
  }
#ifdef DEBUG_TIMING
  native_wait_us += time_us_32() - start;
#endif
  return &frame[0][0] + dvi::ringSlot(strip) * dvi::NATIVE_STRIP_ROWS * native_width;
}

void DviVideo::nativeSubmit() {
  const uint32_t strip = native_strip + native_count;
#ifdef DEBUG_TIMING
  if ((int32_t)(native_rows - strip * dvi::NATIVE_STRIP_ROWS) > 0) {
    native_late++;
  }
  if (native_count + 1 == NATIVE_STRIPS) {
    const uint32_t us = time_us_32() - native_frame_start_us;
    native_frame_max_us = us > native_frame_max_us ? us : native_frame_max_us;
  }
#endif

  // pixels before the tag: the IRQ runs on the other core
  __dmb();
  slot_tag[dvi::ringSlot(strip)] = strip;
  native_count = native_count + 1 == NATIVE_STRIPS ? 0 : native_count + 1;
}

uint32_t DviVideo::nativeMisses() const {
  return native_misses;
}

// Restarts the stream from line 0, in the pending mode if one is set.
void DviVideo::resync() {
  scanout::stop();

  // mode switch: the IRQ is off, the new mode starts with this pass
  if (pending_mode >= 0) {
    native_mode = pending_mode;
    if (native_mode) {
      native_width = pending_width;
    }
    pending_mode = -1;
    native_rows = 0;
    native_count = 0;
    for (uint32_t i = 0; i < dvi::RING_SLOTS; i++) {
      slot_tag[i] = NO_STRIP;
    }
    memset(frame, 0, sizeof(frame));
  }
  // native: the restarted pass begins at a whole pass
  native_rows = dvi::firstStrip(native_rows) * dvi::NATIVE_STRIP_ROWS;

  // a new pass starts at row 0
  pass_base = (beam & ~(PASS_SPAN - 1)) + PASS_SPAN;
  pass_rows = 0;
  beam = pass_base;

  scan_frames = scan_frames + 1;

  scanout::restart();
  resyncs++;
  printf("DVI: scanout resync %u\n", (unsigned)resyncs);
}

void DviVideo::enableIrqs(void *) {
  wake_irq = user_irq_claim_unused(true);
  irq_set_exclusive_handler(wake_irq, wakeIrq);
  irq_set_enabled(wake_irq, true);
  scanout::enableIrq();
  xSemaphoreGive(irqs_ready);
  taskExit();
}

void DviVideo::begin() {
  self = this;
  wake = xSemaphoreCreateBinary();
  scanout::begin();

  // NVIC enables are per core: a short task enables both IRQs over there
  irqs_ready = xSemaphoreCreateBinary();
  taskSpawn(enableIrqs, nullptr, "dvi irq", 1024, configMAX_PRIORITIES - 1, EMULATION_CORE);
  xSemaphoreTake(irqs_ready, portMAX_DELAY);

  rate_start_us = time_us_32();
  scanout::start();
#ifdef HAL_AUDIO_DVI
  const char *mode = "HDMI";
#else
  const char *mode = "DVI";
#endif
#if DVI_ROTATE
  printf("%s 640x480 60 Hz, rotated %d\n", mode, DVI_ROTATE);
#else
  printf("%s 640x480 60 Hz, DVI_SCALE %d, picture %u lines from %u\n", mode, DVI_SCALE,
         (unsigned)PIC_LINES, (unsigned)PIC_TOP);
#endif
}

} // namespace hal

#endif // HAL_VIDEO_DVI_HSTX || HAL_VIDEO_DVI_PIO
#endif // HAL_RP2350
