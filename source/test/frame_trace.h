#ifndef TEST_FRAME_TRACE_H
#define TEST_FRAME_TRACE_H

// Hash of a machine's rendered frames: a change of the drawing code must
// keep every pixel. The test defines `keys` (Input::buttons_get), the frame
// buffer the machine got in init(), and boots the machine; checkFrames()
// then runs it and renders every strip of a frame now and then, as main.cpp
// does (strip cleared before render_row).

#include <stdint.h>
#include <string.h>
#include "../src/machines/machineBase.h"

static uint32_t frameBytesHash(uint32_t h, const void *p, uint32_t n) {
  const uint8_t *b = (const uint8_t *)p;
  for (uint32_t i = 0; i < n; i++) {
    h = (h ^ b[i]) * 16777619u;
  }
  return h;
}

// Changes the latched video state of a rendered frame (e.g. flags the
// recorded frames never reach), called before prepare_frame()
typedef void (*FrameForce)(machineBase *m, int n);

// Keys of frame f: attract, coin, start, then play with a pseudo random
// stick and FIRE toggled every 16 frames. seed starts at TRACE_SEED.
static const uint32_t TRACE_SEED = 11;
static unsigned int traceKeys(int f, uint32_t &seed) {
  static const int COIN = 200, START = 300, PLAY = 400, PRESS = 10;
  static const unsigned int DIRS[4] = {BUTTON_UP, BUTTON_DOWN, BUTTON_LEFT, BUTTON_RIGHT};

  seed = seed * 1664525u + 1013904223u;
  unsigned int keys = f >= COIN && f < COIN + PRESS ? BUTTON_COIN : 0;
  keys |= f >= START && f < START + PRESS ? BUTTON_START : 0;
  if (f >= PLAY) {
    keys |= DIRS[(seed >> 20) & 3];
    keys |= (f / 16) & 1 ? BUTTON_FIRE : 0;
  }
  return keys;
}

// every `every` frames all strips, keys from traceKeys()
static uint32_t framesHash(machineBase *m, uint16_t *fb, unsigned int &keys, int frames,
                           int every, FrameForce force) {
  static const int STRIPS = 36;  // 288 panel lines, as main.cpp

  uint32_t h = 2166136261u, seed = TRACE_SEED;
  for (int f = 0; f < frames; f++) {
    keys = traceKeys(f, seed);
    m->run_frame();
    if (f % every != every - 1) {
      continue;
    }

    if (force) {
      force(m, f / every);
    }
    m->prepare_frame();
    for (int strip = 0; strip < STRIPS; strip++) {
      memset(fb, 0, m->renderBuffer());
      m->render_row(strip);
      h = frameBytesHash(h, fb, m->renderBuffer());
    }
  }
  keys = 0;
  return h;
}

// The frame hash of a booted machine against the recorded one
static void checkFrames(const char *name, machineBase *m, uint16_t *fb, unsigned int &keys,
                        uint32_t expect, FrameForce force = nullptr) {
  static const int FRAMES = 3000, EVERY = 25;
  const uint32_t h = framesHash(m, fb, keys, FRAMES, EVERY, force);
  printf("%s frames: 0x%08x\n", name, h);
#ifndef FRAME_RECORD  // -D FRAME_RECORD: print the hash only
  TEST_ASSERT_EQUAL_HEX32(expect, h);
#endif
}

#endif
