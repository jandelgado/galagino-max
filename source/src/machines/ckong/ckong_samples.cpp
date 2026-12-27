#include "../../catalog.h"
#ifdef GAME_CKONG

#include "ckong_samples.h"

static const uint16_t ROM_MASK = 0x1fff;
static const uint8_t PAGE_NIBBLES = 64;
static const uint8_t END_MARKER = 0x70;
static const int8_t REST = 7;

// a nibble lasts 256 - rate clocks of 768 kHz: 32 a sample at 24 kHz
static const uint32_t CLOCKS_PER_SAMPLE = 32;
static const uint32_t RATE_BASE = 256;

// Per nibble step at full volume. As in MAME: the full range of the DAC is
// 4 times that of an AY voice (30 * AY_GAIN of ckong.h).
static const int32_t GAIN = 88;
static const int32_t VOLUME_MAX = 31;

void CkongSamples::reset() {
  rate = volume = start = loop = 0;
  trigger = false;
}

void CkongSamples::setTrigger(bool on, uint8_t startPage, uint8_t loopPage) {
  if (on && !trigger) {
    start = startPage;
    loop = loopPage;
    starts.fetch_add(1, std::memory_order_release);
  }
  trigger = on;
}

void CkongSamples::tick() {
  const uint8_t data = rom[(address >> 1) & ROM_MASK];
  level = ((address & 1) ? data & 0x0f : data >> 4) - REST;
  address++;

  if (data == END_MARKER) {
    address = loop * PAGE_NIBBLES;
  }
}

void CkongSamples::mix(int16_t *out, int n) {
  const uint8_t s = starts.load(std::memory_order_acquire);
  if (s != startsSeen) {
    startsSeen = s;
    address = start * PAGE_NIBBLES;
  }

  const int32_t step = GAIN * volume / VOLUME_MAX;
  const uint32_t period = RATE_BASE - rate;
  for (int i = 0; i < n; i++) {
    clocks += CLOCKS_PER_SAMPLE;
    while (clocks >= period) {
      clocks -= period;
      if (trigger) {
        tick();
      }
    }
    out[i] += level * step;
  }
}

#endif  // GAME_CKONG
