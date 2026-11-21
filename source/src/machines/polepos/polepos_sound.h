#ifndef POLEPOS_SOUND_H
#define POLEPOS_SOUND_H

#include <atomic>
#include <stdint.h>

#include "../../emulation/biquad.h"
#include "../../emulation/namco52.h"
#include "../../emulation/namco_wsg.h"

// Pole Position sound board without the 54xx (the machine owns a Namco54
// with NAMCO54_POLEPOS): the 8 voice WSG, the engine sample generator and
// the 52xx sample player. MAME namco.cpp (polepos_sound_w),
// namco/polepos_a.cpp, the pre-MCU namco52 model; integer per sample as
// QUALIFIER core/polepos_sound.c (aedile, 0BSD).
//
//   Z80 83c0-83ff WSG registers (plain RAM) -.
//   a200 / a300 engine pitch, latch CLSON ---+--> render(): 24 kHz, galagino
//   06xx cs2: 52xx sample number -------------'    scale (MAME full scale 512)
//
// Writers run on the emulation core, render() on the audio core.
class PoleposSound {
public:
  PoleposSound();

  // waves: the 8 WSG waves; engine: 8 volume slots of 0x800 samples;
  // voice: the 52xx ROM, voiceBytes long
  void attach(const NamcoWave *waves, const uint8_t *engine, const uint8_t *voice, uint16_t voiceBytes);

  static const int WSG_REGS = 0x40;

  void engineLsb(uint8_t v);   // a200: b0 enable, b1-5 pitch low
  void engineMsb(uint8_t v);   // a300: b0-5 pitch high, b3-5 volume slot
  void enable(bool on);        // latch CLSON: WSG on; off clears both engine latches
  void voiceWrite(uint8_t v);  // 52xx command: sample 1-15, 0 none

  // out = WSG + engine + 52xx, not clipped (at most about +-4000)
  void render(const uint8_t *wsgRegs, int16_t *out, int n);

private:
  void renderWsg(const uint8_t *regs, int16_t *out, int n);
  void addEngine(int16_t *out, int n);

  const NamcoWave *waves = nullptr;
  const uint8_t *engine = nullptr;

  // emulation core
  std::atomic<bool> wsgOn{false};
  std::atomic<uint8_t> engLsb{0};   // b0 enable, b1-5 pitch
  std::atomic<uint8_t> engMsb{0};

  // audio core
  uint32_t wsgCount[8] = {};
  static const int ENGINE_SLOTS = 8;
  uint32_t engPos = 0;
  Biquad engFilter[3];
  int32_t engWeight[3];             // filter output into the mix, Q8
  int32_t engMul[ENGINE_SLOTS];     // sample byte -> input volts, per volume slot
  int32_t engAdd[ENGINE_SLOTS];
  Namco52 voice;
};

#endif
