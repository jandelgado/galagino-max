#ifndef AUDIO_RANGE_H
#define AUDIO_RANGE_H

#include <stdint.h>
#include <stdlib.h>
#include <unity.h>

// renderAudio() contract (audio_mix.h): every sample within +-AUDIO_MAX.
// Beyond it Audio's scaling wraps to the other sign, heard as cracks. All
// voices of all chips play the same tone in phase at full volume. Right
// after boot, before anything is rendered.
template <class M, int CHIPS>
static void checkAudioRange(M *m, Ay8910 (&ay)[CHIPS]) {
  static const int CHUNKS = 12;

  for (Ay8910 &chip : ay) {
    for (int voice = 0; voice < 3; voice++) {
      chip.write(2 * voice, 0x00);
      chip.write(2 * voice + 1, 0x02);
      chip.write(8 + voice, 0x0f);
    }
    chip.write(7, 0x38);  // tones on, noise off
  }

  int peak = 0;
  int16_t out[AUDIO_CHUNK];
  for (int c = 0; c < CHUNKS; c++) {
    m->renderAudio(out, AUDIO_CHUNK);
    for (int i = 0; i < AUDIO_CHUNK; i++) {
      peak = abs(out[i]) > peak ? abs(out[i]) : peak;
    }
  }
  TEST_ASSERT_LESS_OR_EQUAL(AUDIO_MAX, peak);
  TEST_ASSERT_GREATER_THAN(AUDIO_MAX / 2, peak);  // the tones do play
}

#endif
