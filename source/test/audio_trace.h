#ifndef TEST_AUDIO_TRACE_H
#define TEST_AUDIO_TRACE_H

// Hash of a machine's rendered audio: a change of the sound code must keep
// every sample. The test boots the machine; checkAudio() then runs it with
// the keys of frame_trace.h and renders the frame's audio after each
// run_frame(), as Audio::transmit() asks for it (AUDIO_CHUNKS_PER_FRAME
// chunks of AUDIO_CHUNK samples).

#include "frame_trace.h"
#include "../src/emulation/audio_mix.h"

static const int AUDIO_CHUNKS_PER_FRAME = 6;  // 24 kHz / 60 Hz / AUDIO_CHUNK

// hash of all samples; `audible` counts the non-zero ones (a silent run
// proves nothing). The key script starts after `boot` frames without keys
// (a coin during a ROM test is lost).
static uint32_t audioHash(machineBase *m, unsigned int &keys, int boot, int frames,
                          uint32_t &audible) {
  int16_t chunk[AUDIO_CHUNK];
  uint32_t h = 2166136261u, seed = TRACE_SEED;
  audible = 0;
  for (int f = 0; f < boot + frames; f++) {
    keys = f < boot ? 0 : traceKeys(f - boot, seed);
    m->run_frame();
    for (int c = 0; c < AUDIO_CHUNKS_PER_FRAME; c++) {
      m->renderAudio(chunk, AUDIO_CHUNK);
      h = frameBytesHash(h, chunk, sizeof(chunk));
      for (int s = 0; s < AUDIO_CHUNK; s++) {
        audible += chunk[s] != 0;
      }
    }
  }
  keys = 0;
  return h;
}

// The audio hash of a booted machine against the recorded one
// Samples at or beyond +-AUDIO_MAX over the checkAudio run: Audio scales
// by 64 in int16, beyond the limit the sound wraps (or clips if clamped).
static uint32_t audioAtLimit(machineBase *m, unsigned int &keys, int boot = 0) {
  static const int FRAMES = 3000;
  int16_t chunk[AUDIO_CHUNK];
  uint32_t seed = TRACE_SEED, count = 0;
  for (int f = 0; f < boot + FRAMES; f++) {
    keys = f < boot ? 0 : traceKeys(f - boot, seed);
    m->run_frame();
    for (int c = 0; c < AUDIO_CHUNKS_PER_FRAME; c++) {
      m->renderAudio(chunk, AUDIO_CHUNK);
      for (int s = 0; s < AUDIO_CHUNK; s++) {
        count += chunk[s] >= AUDIO_MAX || chunk[s] <= -AUDIO_MAX;
      }
    }
  }
  return count;
}

static void checkAudio(const char *name, machineBase *m, unsigned int &keys, uint32_t expect,
                       int boot = 0) {
  static const int FRAMES = 3000;
  uint32_t audible;
  const uint32_t h = audioHash(m, keys, boot, FRAMES, audible);
  printf("%s audio: 0x%08x, %u audible samples\n", name, h, audible);
  TEST_ASSERT_TRUE(audible > 0);
#ifndef FRAME_RECORD  // -D FRAME_RECORD: print the hash only
  TEST_ASSERT_EQUAL_HEX32(expect, h);
#endif
}

#endif
