#ifndef CKONG_SAMPLES_H
#define CKONG_SAMPLES_H

#include <atomic>
#include <stdint.h>

// Sample player of the Crazy Climber sound board (MAME shared/cclimber_a.cpp):
// 4-bit samples from an 8 KB ROM, two a byte, high nibble first.
//
//   start page * 64 --> |nibbles ...|70| --> loop page * 64 --> ...
//                                    end marker
//
// The game "stops" a sample by a loop page that holds only end markers: the
// output rests at 7. The emulation core writes the registers, mix() runs on
// the audio core.
class CkongSamples {
public:
  void init(const uint8_t *samples) { rom = samples; }
  void reset();

  void setRate(uint8_t v) { rate = v; }
  void setVolume(uint8_t v) { volume = v & 0x1f; }

  // a rising edge starts at the page, low holds the output
  void setTrigger(bool on, uint8_t startPage, uint8_t loopPage);

  // adds n samples at 24 kHz
  void mix(int16_t *out, int n);

private:
  void tick();

  const uint8_t *rom = nullptr;

  // written by the emulation core
  volatile uint8_t rate = 0, volume = 0, start = 0, loop = 0;
  volatile bool trigger = false;
  std::atomic<uint8_t> starts{0};

  // audio core
  uint8_t startsSeen = 0;
  uint32_t address = 0;  // in nibbles
  uint32_t clocks = 0;   // since the last nibble
  int8_t level = 0;
};

#endif
