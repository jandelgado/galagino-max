#ifndef FRAME_STATS_H
#define FRAME_STATS_H

#include <stdint.h>
#include <string.h>

// Work time per frame of one core, always compiled in, so the image that
// is measured is the image that ships (a DEBUG_TIMING build has another
// link layout and with it another flash cache behaviour).
//
//   writer core: add(us) once per frame
//   video core:  reads the buckets (debug link "@perf"), then clear()
//
// One writer, no lock: a reader may see a frame half counted, and clear()
// only asks the writer to restart, so no count is lost to a race.
class FrameStats {
public:
  static const uint8_t BUCKETS = 80;
  static const uint32_t BUCKET_US = 250; // the last bucket takes all above 19.75 ms

  void add(uint32_t us) {
    if (restart) {
      restart = false;
      memset(bucket, 0, sizeof(bucket));
      max_us = 0;
      count = 0;
    }

    const uint32_t b = us / BUCKET_US;
    bucket[b < BUCKETS ? b : BUCKETS - 1]++;
    count++;
    if (us > max_us) {
      max_us = us;
    }
  }

  void clear() { restart = true; }

  uint32_t frames() const { return restart ? 0 : count; }
  uint32_t maxUs() const { return restart ? 0 : max_us; }
  uint16_t frames(uint8_t b) const { return restart ? 0 : bucket[b]; }

private:
  uint16_t bucket[BUCKETS] = {}; // wraps after 18 min in one bucket
  uint32_t max_us = 0;
  uint32_t count = 0;
  volatile bool restart = false;
};

#endif // FRAME_STATS_H
