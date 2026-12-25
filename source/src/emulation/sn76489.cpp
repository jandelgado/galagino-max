#include "sn76489.h"

// output per volume: 2 dB per step, 15 is off (MAME sn76496 vol_table)
static const uint8_t LEVELS[16] = {90, 71, 57, 45, 36, 28, 23, 18, 14, 11, 9, 7, 6, 5, 4, 0};

Sn76489::Sn76489(int inc, uint8_t flags) : inc(inc), flags(flags) {}

// MAME sn76496.cpp write(): a latch byte (bit 7) selects the register and
// carries its low 4 bits, a data byte carries the high 6 bits of a tone
// period, or a whole volume / noise value
void Sn76489::write(uint8_t data) {
  if (data & LATCH) {
    latch = (data >> 4) & 0x07;
  }
  const int ch = latch >> 1;
  if (latch & 1) {
    setVolume(ch, data & 0x0f);
    return;
  }
  if (ch == NOISE) {
    noise_reg = data & 0x07;
    noise_writes++;
    updateNoisePeriod();
    return;
  }
  if (data & LATCH) {
    period[ch] = (period[ch] & 0x3f0) | (data & 0x0f);
  } else {
    period[ch] = (period[ch] & 0x00f) | ((data & 0x3f) << 4);
  }
  if (ch == TONE2) {
    updateNoisePeriod();
  }
}

void Sn76489::setVolume(int ch, int vol) {
  volume[ch] = vol;
  if (!(flags & HOLD_SHORT_NOTES)) {
    return;
  }
  if (vol < min_volume[ch]) {
    min_volume[ch] = vol;
  }
  if (vol < OFF) {
    hold[ch] = HOLD_RENDERS;
  }
}

// noise rate N/512, N/1024, N/2048 or tone 2 output (shifts every 2 tone
// periods, MAME sn76496)
void Sn76489::updateNoisePeriod(void) {
  const int rate = noise_reg & 0x03;
  if (rate != FOLLOW_TONE2) {
    period[NOISE] = NOISE_BASE << rate;
    return;
  }
  period[NOISE] = 2 * (period[TONE2] ? period[TONE2] : PERIOD_0);
}

void Sn76489::render(int16_t *out, int n) {
  int vol[CHANNELS];
  for (int c = 0; c < CHANNELS; c++) {
    vol[c] = volume[c];
    if (vol[c] < OFF) {
      hold[c] = 0;  // heard, no need to hold it
    } else if (hold[c] > 0) {
      vol[c] = min_volume[c];
      hold[c]--;
    }
    if (hold[c] == 0) {
      min_volume[c] = OFF;
    }
    if (c != NOISE && period[c] * FRAC < inc) {
      vol[c] = OFF;  // above half the sample rate: inaudible, would alias
    }
  }

  // a write of the noise register restarts the noise (MAME write(), case 6);
  // counted, as the write comes from the other core
  const uint8_t writes = noise_writes;
  if (writes != noise_restarts) {
    noise_restarts = writes;
    noise_lfsr = LFSR_START;
  }

  // MAME in_noise_mode(): without the second tap one bit circles
  const uint32_t white = (noise_reg & WHITE) ? 1 : 0;

  for (int i = 0; i < n; i++) {
    int16_t sample = 0;
    for (int c = 0; c < CHANNELS; c++) {
      const int p = period[c];
      if (vol[c] >= OFF || p <= 0) {
        continue;
      }
      counter[c] -= inc;
      while (counter[c] <= 0) {
        counter[c] += p * FRAC;
        if (c == NOISE) {
          const uint32_t feedback = (noise_lfsr ^ (noise_lfsr >> 1 & white)) & 0x01;
          noise_lfsr = (noise_lfsr >> 1) | (feedback << 14);
          toggle[c] = (noise_lfsr & 0x01) ? 1 : -1;
        } else {
          toggle[c] = -toggle[c];
        }
      }
      sample += toggle[c] * LEVELS[vol[c]];
    }
    out[i] = sample;
  }
}
