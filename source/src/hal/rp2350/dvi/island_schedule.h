#ifndef HAL_RP2350_ISLAND_SCHEDULE_H
#define HAL_RP2350_ISLAND_SCHEDULE_H

// Which HDMI data island a line carries, for every scanout: Audio Clock
// Regeneration and the InfoFrames on fixed vblank lines, else a sample
// packet when one is due (48 kHz, each 24 kHz sample twice, four per
// packet: 200 a frame), else a null packet. A line buffer keeps its island
// slot: a null island is written only when the slot held something else.
// No SDK dependencies, so host tests cover it.

#include <stdint.h>
#include "hdmi_packet.h"
#include "timing.h"

namespace hal {
namespace hdmi {

const uint32_t AUDIO_HZ = 48000;
const uint32_t PACKET_SAMPLES = 4;
const uint32_t ACR_N = 6144;  // HDMI table for 48 kHz at 25.2 MHz
const uint32_t ACR_CTS = 25200;
const uint32_t AVI_LINE = 1;
const uint32_t AUDIO_INFO_LINE = 2;

// KEEP: the slot already holds this line's null island
enum class Island : uint8_t { KEEP, NULL_PACKET, ACR, AVI, AUDIO_INFO, SAMPLES };
// what a line buffer's island slot holds
enum class Held : uint8_t { OTHER, NULL_OFF, NULL_PULSE };

struct IslandSchedule {
  uint32_t audio_due;  // samples x line rate
  uint32_t cs_frame;   // IEC 60958 channel status frame
  uint32_t underruns;  // sample packets sent from an empty ring
};

// once per scanline sent
static inline HAL_FAST_CODE void scheduleLine(IslandSchedule &s) {
  s.audio_due += AUDIO_HZ;
}

// Island of `scanline`; updates what `held`'s buffer holds afterwards.
static inline HAL_FAST_CODE Island pickIsland(IslandSchedule &s, uint32_t scanline, Held &held) {
  const bool vpulse = dvi::inVsyncPulse(scanline);
  const bool backPorch = scanline >= dvi::V_FRONT_PORCH + dvi::V_SYNC_WIDTH && scanline < dvi::V_BLANK;
  const Held null = vpulse ? Held::NULL_PULSE : Held::NULL_OFF;
  const Held before = held;
  held = Held::OTHER;

  if (scanline == dvi::V_FRONT_PORCH || (backPorch && scanline % 4 == 0)) {
    return Island::ACR;
  }
  if (scanline == AVI_LINE) {
    return Island::AVI;
  }
  if (scanline == AUDIO_INFO_LINE) {
    return Island::AUDIO_INFO;
  }

  if (s.audio_due < PACKET_SAMPLES * dvi::LINE_HZ) {
    held = null;
    return before == null ? Island::KEEP : Island::NULL_PACKET;
  }
  s.audio_due -= PACKET_SAMPLES * dvi::LINE_HZ;
  return Island::SAMPLES;
}

// The sample packet of a SAMPLES line: two samples from `ring`, silence
// (and an underrun) if it is empty.
template <class Ring>
static inline HAL_FAST_CODE void nextSamples(IslandSchedule &s, Packet &p, Ring &ring) {
  int16_t pair[2] = {0, 0};
  if (!ring.pop(pair, 2)) {
    s.underruns++;
  }
  const int16_t samples[PACKET_SAMPLES] = {pair[0], pair[0], pair[1], pair[1]};
  s.cs_frame = samplePacket(p, samples, s.cs_frame);
}

} // namespace hdmi
} // namespace hal

#endif // HAL_RP2350_ISLAND_SCHEDULE_H
