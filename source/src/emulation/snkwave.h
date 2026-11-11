#ifndef SNKWAVE_H
#define SNKWAVE_H

#include <stdint.h>

// SNK Wave (MAME sound/snkwave.cpp): one voice playing a programmable
// 16 step waveform. 6 bit registers:
//   0, 1  frequency bits 11..6, 5..0 (0xfff: silent)
//   2..5  waveform: two 3 bit steps each into a 4 bit DAC, played
//         forwards (+8) then backwards mirrored: steps 01234567 play as
//         89ABCDEF76543210
// Each 8 MHz clock counts up from the frequency to 0x1000, then the next
// step plays. write() runs on the emulation core, render() on the video
// core, no lock (as the AY registers).
class SnkWave {
public:
  static const uint8_t REGS = 6;

  // peak: output at full scale, e.g. 154 for +-154
  explicit SnkWave(int16_t peak) : peak(peak) { reset(); }
  void reset();
  void write(uint8_t reg, uint8_t value);
  // adds n samples at 24 kHz to out
  void render(int16_t *out, int n);

private:
  static const uint8_t STEPS = 16;
  static const uint16_t SILENT = 0xfff;

  const int16_t peak;
  volatile uint16_t frequency = SILENT;
  volatile int8_t wave[STEPS]; // DAC level - 7.5, doubled: -15..15
  // video core: counter towards 0x1000, current step, fraction of a clock
  uint16_t counter = 0;
  uint8_t pos = 0;
  uint16_t frac = 0;
};

#endif
