#include "../../catalog.h"
#if defined(GAME_POLEPOS) || defined(GAME_POLEPOS2)

#include "polepos_sound.h"

#include <algorithm>
#include <math.h>

#include "../../hal/hal_attr.h"

// Levels on galagino's scale: MAME full scale (1.0) = 512, times MAME's
// speaker routes (WSG 0.80, discrete 0.90, engine 0.90 * 0.77).
static const double OUTPUT_HZ = 24000;
static const int SIG_Q = 20;                  // filter signal: volts << SIG_Q
static const double VOLT = 1 << SIG_Q;
static const double SCALE = 512;

// Mix on top of MAME's balance (user, by ear on the device): MAME's mix
// sits ~3x below galagino's other games and leaves the music near the DAC
// floor next to the brake squeal. The 54xx (brake, crash) is halved in
// polepos::renderAudio(). No clipping in a race with braking.
static const double MIX_WSG = 4, MIX_ENGINE = 2.5, MIX_VOICE = 1.7;

// WSG (MAME namco.cpp, 8 voices, 96 kHz clock doubled to 192 kHz, 16
// fraction bits): 8 counts per output sample, so the wave step is
// count >> 13 as on the 3 voice WSG. A voice: wave (-7..8) x (left + right)
// volume (0..30); MAME level (n - 8) * volume * 32 / 32768 per side.
static const int WSG_VOICES = 8;
static const int WSG_STEP_SHIFT = 13;
static const int32_t WSG_GAIN_Q10 = (int32_t)(MIX_WSG * 0.80 * SCALE / 1024 / 2 * 1024 + 0.5);
static const uint8_t WSG_SILENT = 0x08;        // reg 0x23 + 4n: 52xx / 54xx selected

// engine (polepos_a.cpp): a 2 KB sample per volume slot, pitch from the
// two latches, three filters into one op-amp
static const uint32_t ENGINE_CLOCK = 3072000 / 16;
static const int ENGINE_POS_SHIFT = 12;
static const uint32_t ENGINE_SLOT_MASK = 0x7ff;
static const uint8_t ENGINE_ON = 0x01, ENGINE_LSB_MASK = 0x3e, ENGINE_MSB_MASK = 0x3f;
static const double ENGINE_GAIN = MIX_ENGINE * 0.90 * 0.77 * SCALE;
// MAME computes the engine filters for its 48 kHz output rate but runs them
// on the 24 kHz engine stream: every corner sits an octave lower (150 Hz
// band pass at 75 Hz). Kept as MAME: the engine's fundamental, and its
// level dropping with the pitch in curves, sound as there.
static const double ENGINE_DESIGN_HZ = 48000;
static const double R_FILT_OUT[3] = {4.7e3, 7.5e3, 10e3};

// R166-R168 shorted by the 4066: MAME uses R166 for all three shunts
static const double R166 = 1000, R167 = 2200, R168 = 4700, R_SHUNT = 1.0 / (1.0 / R166 + 1.0 / 250);

// 52xx (pre-MCU namco52): nibbles at 1.536 MHz / 384 = 4 kHz, low nibble
// first; sample n spans table[n - 1] .. table[n], bytes at 0x00 / 0x10
static const int VOICE_SAMPLES_PER_NIBBLE = 6;
static const uint8_t VOICE_TABLE_HI = 0x10;
static const double VOICE_GAIN = MIX_VOICE * 16383.0 / 32768 * 0.90 * SCALE;
static const double DAC_ON = 4.0, VREF = 2.0;
static const double VOICE_LADDER[4] = {100e3, 47e3, 22e3, 10e3};

// op-amp rails (0 V, 5 V - 1.5 V) shifted by vRef; MAME clamps the 52xx
// channel at vRef (0 V), no negative half
static const int32_t CLIP_HI = (int32_t)(1.5 * VOLT), CLIP_LO = (int32_t)(-2.0 * VOLT);
static const int32_t VOICE_CLIP_LO = 0;

static inline int32_t clip(int32_t y, int32_t lo) {
  return y > CLIP_HI ? CLIP_HI : (y < lo ? lo : y);
}

PoleposSound::PoleposSound() {
  engFilter[0].opampBandpass(220e3f, 33e3f, 390e3f, 0.01e-6f, 0.01e-6f, ENGINE_DESIGN_HZ);
  engFilter[1].opampBandpass(150e3f, 22e3f, 330e3f, 0.0047e-6f, 0.0047e-6f, ENGINE_DESIGN_HZ);
  engFilter[2].setup(Biquad::HIGHPASS, 950, 1 / 0.707f, 1, ENGINE_DESIGN_HZ);

  const double r_total = 1.0 / (1.0 / R_FILT_OUT[0] + 1.0 / R_FILT_OUT[1] + 1.0 / R_FILT_OUT[2]);
  for (int k = 0; k < 3; k++) {
    engWeight[k] = (int32_t)(r_total / 2 / R_FILT_OUT[k] * ENGINE_GAIN * 256 + 0.5);
  }

  // input (3.4 V / 255 * sample - 2 V) * volume, per volume slot
  for (int slot = 0; slot < ENGINE_SLOTS; slot++) {
    const double vol = ((slot & 4 ? R168 : R_SHUNT) + (slot & 2 ? R167 : R_SHUNT) +
                        (slot & 1 ? R166 : R_SHUNT) + 2200) / 10000;
    engMul[slot] = (int32_t)(3.4 / 255 * vol * VOLT);
    engAdd[slot] = (int32_t)(-2.0 * vol * VOLT);
  }

  double g = 0;
  for (int bit = 0; bit < 4; bit++) {
    g += 1.0 / VOICE_LADDER[bit];
  }
  for (int i = 0; i < 16; i++) {
    double cur = 0;
    for (int bit = 0; bit < 4; bit++) {
      cur += (i >> bit & 1) ? DAC_ON / VOICE_LADDER[bit] : 0;
    }
    voiceDac[i] = (int32_t)((cur / g - VREF) * VOLT);
  }
  voiceHp.setup(Biquad::HIGHPASS, 100, 1 / 0.3f, 1, OUTPUT_HZ);
  voiceLp.setup(Biquad::LOWPASS, 1200, 1 / 0.8f, 0.5f, OUTPUT_HZ);
}

void PoleposSound::attach(const NamcoWave *w, const uint8_t *e, const uint8_t *v, uint16_t bytes) {
  waves = w;
  engine = e;
  voice = v;
  voiceBytes = bytes;
}

void PoleposSound::engineLsb(uint8_t v) {
  engLsb.store(v, std::memory_order_relaxed);
}

void PoleposSound::engineMsb(uint8_t v) {
  engMsb.store(v & ENGINE_MSB_MASK, std::memory_order_relaxed);
}

void PoleposSound::enable(bool on) {
  wsgOn.store(on, std::memory_order_relaxed);
  if (!on) {
    engineLsb(0);
    engineMsb(0);
  }
}

void PoleposSound::voiceWrite(uint8_t v) {
  v &= 0x0f;
  if (v) {
    voiceCmd.store(v, std::memory_order_release);
  }
}

void HAL_HOT_CODE PoleposSound::render(const uint8_t *wsgRegs, int16_t *out, int n) {
  renderWsg(wsgRegs, out, n);
  addEngine(out, n);
  addVoice(out, n);
}

void HAL_HOT_CODE PoleposSound::renderWsg(const uint8_t *regs, int16_t *out, int n) {
  const bool on = wsgOn.load(std::memory_order_relaxed);
  const signed char *wave[WSG_VOICES];
  uint32_t freq[WSG_VOICES];
  int32_t volume[WSG_VOICES];
  for (int ch = 0; ch < WSG_VOICES; ch++) {
    const uint8_t *r = regs + ch * 4;
    wave[ch] = waves[r[0x23] & 7];
    freq[ch] = r[0] | r[1] << 8;

    // four cabinet speakers folded to mono by the loudest: the music plays
    // one voice per speaker, an average of the four left it 4x too quiet
    const int speaker = std::max(std::max(r[3] >> 4, r[3] & 0x0f), std::max(r[2] >> 4, r[0x23] >> 4));
    volume[ch] = (on && !(r[0x23] & WSG_SILENT)) ? speaker * 2 : 0;
  }

  for (int i = 0; i < n; i++) {
    int32_t v = 0;
    for (int ch = 0; ch < WSG_VOICES; ch++) {
      if (volume[ch]) {
        v += volume[ch] * wave[ch][(wsgCount[ch] >> WSG_STEP_SHIFT) & 0x1f];
      }
      wsgCount[ch] += freq[ch];
    }
    out[i] = (int16_t)((v * WSG_GAIN_Q10) >> 10);
  }
}

void HAL_HOT_CODE PoleposSound::addEngine(int16_t *out, int n) {
  const uint8_t lsb = engLsb.load(std::memory_order_relaxed);
  if (!(lsb & ENGINE_ON)) {
    return;
  }
  const uint8_t msb = engMsb.load(std::memory_order_relaxed);
  const uint32_t clock = ENGINE_CLOCK * ((msb + 1) * 64 + (lsb & ENGINE_LSB_MASK) + 1) / (64 * 64);
  const uint32_t step = (clock << ENGINE_POS_SHIFT) / (uint32_t)OUTPUT_HZ;
  const int slot = (msb >> 3) & (ENGINE_SLOTS - 1);
  const uint8_t *base = engine + slot * (ENGINE_SLOT_MASK + 1);
  const int32_t mul = engMul[slot], add = engAdd[slot];

  for (int i = 0; i < n; i++) {
    const int32_t x = base[(engPos >> ENGINE_POS_SHIFT) & ENGINE_SLOT_MASK] * mul + add;
    int32_t v = 0;
    for (int k = 0; k < 3; k++) {
      v += (clip(engFilter[k].step(x), CLIP_LO) >> 8) * engWeight[k];
    }
    out[i] += (int16_t)(v >> SIG_Q);
    engPos += step;
  }
}

void HAL_HOT_CODE PoleposSound::addVoice(int16_t *out, int n) {
  const uint8_t cmd = voiceCmd.exchange(0, std::memory_order_acquire);
  if (cmd) {
    const uint16_t start = voice[cmd - 1] | voice[cmd - 1 + VOICE_TABLE_HI] << 8;
    uint16_t end = voice[cmd] | voice[cmd + VOICE_TABLE_HI] << 8;
    end = end > voiceBytes ? voiceBytes : end;
    voiceStart = start;
    voiceNibbles = end > start ? (uint16_t)((end - start) * 2) : 0;
    voicePos = 0;
    voicePhase = 0;
    voiceHp.reset();
    voiceLp.reset();
  }

  static const int32_t gain = (int32_t)(VOICE_GAIN + 0.5);
  for (int i = 0; i < n && voiceNibbles; i++) {
    const uint8_t b = voice[voiceStart + (voicePos >> 1)];
    const uint8_t nibble = (voicePos & 1) ? b >> 4 : b & 0x0f;
    const int32_t y = clip(voiceLp.step(voiceHp.step(voiceDac[nibble])), VOICE_CLIP_LO);
    out[i] += (int16_t)((y * gain) >> SIG_Q);

    if (++voicePhase < VOICE_SAMPLES_PER_NIBBLE) {
      continue;
    }
    voicePhase = 0;
    if (++voicePos >= voiceNibbles) {
      voiceNibbles = 0;
    }
  }
}

void PoleposSound::Biquad::setup(Type type, float fc, float d, float gain, double designHz) {
  const double two_over_t = 2.0 * designHz;
  const double w = designHz * 2.0 * tan(M_PI * fc / designHz);
  const double den = two_over_t * two_over_t + d * w * two_over_t + w * w;
  double c0 = 0, c1 = 0, c2 = 0;
  switch (type) {
    case LOWPASS: c0 = c2 = w * w / den; c1 = 2 * c0; break;
    case HIGHPASS: c0 = c2 = two_over_t * two_over_t / den; c1 = -2 * c0; break;
    case BANDPASS: c0 = d * w * two_over_t / den; c2 = -c0; break;
  }
  const double q = 1 << 28;
  a1 = (int32_t)(2.0 * (-two_over_t * two_over_t + w * w) / den * q);
  a2 = (int32_t)((two_over_t * two_over_t - d * w * two_over_t + w * w) / den * q);
  b0 = (int32_t)(c0 * gain * q);
  b1 = (int32_t)(c1 * gain * q);
  b2 = (int32_t)(c2 * gain * q);
  reset();
}

// op-amp multipole band pass (MAME opamp_m_bandpass_setup)
void PoleposSound::Biquad::opampBandpass(float r1, float r2, float r3, float c1, float c2, double designHz) {
  const double gain = r2 / (r1 + r2);
  const double r_in = 1.0 / (1.0 / r1 + 1.0 / r2);
  const double fc = 1.0 / (2 * M_PI * sqrt(r_in * r3 * c1 * c2));
  const double d = (c1 + c2) / sqrt(r3 / r_in * c1 * c2);
  setup(BANDPASS, (float)fc, (float)d, (float)(gain * -r3 / r_in * c2 / (c1 + c2)), designHz);
}

#endif // GAME_POLEPOS || GAME_POLEPOS2
