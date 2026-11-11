#include "snkwave.h"
#include "../hal/hal_attr.h"

// GAME_NO_IRAM (remote builds): in flash, the Pico 2 W remote image needs
// the RAM for its Arena
#ifdef GAME_NO_IRAM
#define SNKWAVE_HOT
#else
#define SNKWAVE_HOT HAL_HOT_CODE
#endif

// 8 MHz clocks per 24 kHz sample: 333 1/3
static const uint32_t CLOCK = 8000000;
static const uint32_t RATE = 24000;
static const uint32_t CLOCKS = CLOCK / RATE;
static const uint32_t CLOCKS_FRAC = CLOCK % RATE;
static const uint16_t COUNTER_END = 0x1000;
static const uint8_t REG_BITS = 0x3f;
static const uint8_t STEP_MAX = 16; // |wave[]| < 16

void SnkWave::reset() {
  frequency = SILENT;
  for (uint8_t reg = 2; reg < REGS; reg++) {
    write(reg, 0);
  }
  counter = 0;
  pos = 0;
  frac = 0;
}

void SnkWave::write(uint8_t reg, uint8_t value) {
  value &= REG_BITS;
  if (reg == 0) {
    frequency = (frequency & 0x03f) | (value << 6);
    return;
  }
  if (reg == 1) {
    frequency = (frequency & 0xfc0) | value;
    return;
  }
  if (reg >= REGS) {
    return;
  }

  // DAC 8 + step forwards, 7 - step on the mirror; centered on 7.5 (MAME
  // update_waveform keeps a small DC offset instead): no DC, a whole
  // pass sums to 0
  const uint8_t i = reg - 2;
  const int8_t a = int8_t(2 * (value >> 3) + 1);
  const int8_t b = int8_t(2 * (value & 7) + 1);
  wave[2 * i] = a;
  wave[2 * i + 1] = b;
  wave[STEPS - 2 - 2 * i] = int8_t(-b);
  wave[STEPS - 1 - 2 * i] = int8_t(-a);
}

// mean step value over each sample's clocks, as MAME integrates over its
// 256 clock output samples. High pitches pass the waveform several times a
// sample: whole passes sum to 0, skipped.
void SNKWAVE_HOT SnkWave::render(int16_t *out, int n) {
  const uint16_t freq = frequency;
  if (freq == SILENT) {
    return;
  }
  const uint32_t pass = (COUNTER_END - freq) * STEPS;

  for (int s = 0; s < n; s++) {
    uint32_t loops = CLOCKS;
    frac += CLOCKS_FRAC;
    if (frac >= RATE) {
      frac -= RATE;
      loops++;
    }

    const uint32_t clocks = loops;
    loops %= pass;
    int32_t sum = 0;
    while (loops) {
      const uint32_t steps = COUNTER_END - counter;
      if (steps > loops) {
        sum += wave[pos] * int32_t(loops);
        counter += loops;
        break;
      }
      sum += wave[pos] * int32_t(steps);
      loops -= steps;
      counter = freq;
      pos = (pos + 1) & (STEPS - 1);
    }
    out[s] += int16_t(sum * peak / int32_t(STEP_MAX * clocks));
  }
}
