#ifndef HAL_RP2350_CONSOLE_LINES_H
#define HAL_RP2350_CONSOLE_LINES_H

// Console output in whole lines (sys.cpp). Both cores print to USB: the
// video core directly, the emulation core through a ring that a task on the
// video core drains. A printf reaches the driver in pieces, so without
// lines the drain put the other core's text into the middle of a line:
//
//   "@perf emulation frames=600 hist=8:1,9:1Nunchuk disconnected!"
//
// Each core collects a line (LineBuffer) and passes it on at the newline;
// the drain takes one line at a time from the ring. USB writes are atomic
// per call (stdio_usb's mutex), so lines never mix. No SDK dependencies,
// so host tests cover it.

#include <stdint.h>

namespace hal {
namespace console {

// Longer lines leave in pieces, and another core's line may land between
// them. The video core prints the debug link replies: @perf with 80
// buckets takes up to ~690 chars.
const uint32_t LINE_BYTES = 256;
const uint32_t VIDEO_LINE_BYTES = 768;
const uint32_t RING_BYTES = 2048;

template <uint32_t N>
struct LineBuffer {
  char text[N];
  uint32_t len;
};

// Appends `n` chars; emit(text, len) gets every complete line (newline
// included) and every full buffer.
template <uint32_t N, class Emit>
static inline void put(LineBuffer<N> &b, const char *s, int n, Emit emit) {
  for (int i = 0; i < n; i++) {
    b.text[b.len++] = s[i];
    if (s[i] == '\n' || b.len == N) {
      emit(b.text, b.len);
      b.len = 0;
    }
  }
}

struct Ring {
  char data[RING_BYTES];
  uint32_t head;  // next write
  uint32_t tail;  // next read
};

// A line that does not fit is dropped whole: a cut one glues to the next.
static inline void push(Ring &r, const char *s, uint32_t n) {
  if (RING_BYTES - (r.head - r.tail) < n) {
    return;
  }
  for (uint32_t i = 0; i < n; i++) {
    r.data[r.head++ % RING_BYTES] = s[i];
  }
}

// The next line (up to `max` chars) into `out`; its length, 0: empty.
static inline uint32_t popLine(Ring &r, char *out, uint32_t max) {
  uint32_t n = 0;
  while (n < max && r.tail != r.head) {
    const char c = r.data[r.tail++ % RING_BYTES];
    out[n++] = c;
    if (c == '\n') {
      break;
    }
  }
  return n;
}

} // namespace console
} // namespace hal

#endif // HAL_RP2350_CONSOLE_LINES_H
