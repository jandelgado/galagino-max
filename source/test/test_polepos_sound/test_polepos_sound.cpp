#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unity.h>

// Pole Position sound board (WSG, engine, 52xx) and the machine's mix with
// the 54xx. ROM headers come from romconv (./convert.sh polepos); without
// them the test is skipped.
#if __has_include("../../src/machines/polepos/polepos_sound_roms.h")
#define HAVE_ROM 1
#define ENABLE_POLEPOS
#define Z80_TABLES_INCLUDED
#include "../../src/emulation/lzma/LzmaDec.c"
#include "../../src/emulation/arena.cpp"
#include "../../src/emulation/blit.cpp"
#include "../../src/cpus/z80/Z80.c"
#include "../../src/cpus/mb88xx/mb88xx.cpp"
#include "../../src/emulation/namco54.cpp"
#include "../../src/emulation/z80_step.cpp"
#include "../../src/machines/namco54/namco54_program.cpp"
#include "../../src/emulation/biquad.cpp"
#include "../../src/emulation/namco52.cpp"
#include "../../src/machines/polepos/polepos_sound.cpp"
#define private public
#define protected public
#include "../../src/machines/mappedZ80.cpp"
#include "../../src/emulation/namco51.cpp"
#include "../../src/machines/polepos/polepos_customs.cpp"
#include "../../src/machines/polepos/polepos_video.cpp"
#include "../../src/machines/polepos/polepos_board.cpp"
#include "../../src/machines/polepos/polepos.cpp"
// last: z8000cpu.h's macros (RB, RW, SP, ...) would hit the other sources
#include "../../src/cpus/z8002/z8002.cpp"
#undef private
#undef protected
#endif

void setUp(void) {}
void tearDown(void) {}

#ifdef HAVE_ROM
static unsigned int keys;
unsigned int Input::buttons_get(void) { return keys; }
bool Input::demoSoundsOff(void) { return false; }

static polepos *machine;

extern "C" {
unsigned char OpZ80_INL(unsigned short a) { return machine->opZ80(a); }
unsigned char OpPrefixZ80_INL(unsigned short a) { return machine->opZ80(a); }
unsigned char RdZ80(unsigned short a) { return machine->rdZ80(a); }
void WrZ80(unsigned short a, unsigned char v) { machine->wrZ80(a, v); }
unsigned char InZ80(unsigned short p) { return machine->inZ80(p); }
void OutZ80(unsigned short p, unsigned char v) { machine->outZ80(p, v); }
void PatchZ80(Z80 *) {}
word LoopZ80(Z80 *) { return INT_NONE; }
}

static Input input;
static unsigned short frame_buffer[256 * 8];
static sprite_S sprites[128];
alignas(4) static unsigned char memory[RAMSIZE];

static const int RATE = 24000;
static const int N = RATE / 10;
static int16_t buf[N];
static uint8_t regs[PoleposSound::WSG_REGS];

// planned assets (flash or Arena per layout); unpacked on first use, before
// test_mix_range resets the Arena
static polepos_engine_asset engineRom(polepos_engine_blob);
static polepos_voice_asset voiceRom(polepos_voice_blob);

static PoleposSound *fresh(void) {
  memset(regs, 0, sizeof(regs));
  PoleposSound *s = new PoleposSound();
  s->attach(polepos_wavetable, engineRom.data(), voiceRom.data(), (uint16_t)voiceRom.size());
  return s;
}

static void render(PoleposSound &s, int16_t *out, int n) {
  for (int i = 0; i < n; i += 64) {
    s.render(regs, out + i, n - i < 64 ? n - i : 64);
  }
}

static int peak(const int16_t *b, int n) {
  int p = 0;
  for (int i = 0; i < n; i++) {
    p = abs(b[i]) > p ? abs(b[i]) : p;
  }
  return p;
}

static int crossings(const int16_t *b, int n) {
  int c = 0;
  for (int i = 1; i < n; i++) {
    c += (b[i - 1] < 0) != (b[i] < 0);
  }
  return c;
}

// voice 0, frequency 0x1000: 32 wave steps of 8192 counts, a period of 64
// samples; CLSON off silences the WSG
static void test_wsg_voice(void) {
  PoleposSound *s = fresh();
  regs[0x00] = 0x00;
  regs[0x01] = 0x10;
  regs[0x03] = 0xff;   // front left / right at 15
  regs[0x23] = 0x00;   // wave 0, rear left 0
  s->enable(true);
  render(*s, buf, N);
  TEST_ASSERT_GREATER_THAN(20, peak(buf, N));

  int best = 0;
  long bestDiff = -1;
  for (int lag = 40; lag <= 100; lag++) {
    long diff = 0;
    for (int i = 0; i + lag < N; i++) {
      diff += abs(buf[i] - buf[i + lag]);
    }
    if (bestDiff < 0 || diff < bestDiff) {
      bestDiff = diff;
      best = lag;
    }
  }
  TEST_ASSERT_INT_WITHIN(1, 64, best);

  regs[0x23] = 0x08;   // 52xx / 54xx selected: voice silent
  render(*s, buf, N);
  TEST_ASSERT_EQUAL_INT(0, peak(buf, N));

  regs[0x23] = 0x00;
  s->enable(false);
  render(*s, buf, N);
  TEST_ASSERT_EQUAL_INT(0, peak(buf, N));
  delete s;
}

// the music plays one voice per cabinet speaker (front left only, ...): as
// loud as the same voice on all four speakers
static void test_wsg_one_speaker(void) {
  PoleposSound *s = fresh();
  regs[0x00] = 0x00;
  regs[0x01] = 0x10;
  regs[0x02] = 0xf0;   // rear right 15
  regs[0x03] = 0xff;   // front left / right 15
  regs[0x23] = 0xf0;   // wave 0, rear left 15
  s->enable(true);
  render(*s, buf, N);
  const int all = peak(buf, N);

  delete s;
  s = fresh();
  regs[0x01] = 0x10;
  regs[0x03] = 0xf0;   // front left only
  s->enable(true);
  render(*s, buf, N);
  TEST_ASSERT_EQUAL_INT(all, peak(buf, N));
  delete s;
}

// enable bit clear: silence; a higher pitch latch: more zero crossings
static void test_engine(void) {
  PoleposSound *s = fresh();
  s->enable(true);
  s->engineMsb(0x08);
  s->engineLsb(0x00);
  render(*s, buf, N);
  TEST_ASSERT_EQUAL_INT(0, peak(buf, N));

  s->engineLsb(0x01);
  render(*s, buf, N);   // filters settle
  render(*s, buf, N);
  const int low = crossings(buf, N);
  TEST_ASSERT_GREATER_THAN(20, peak(buf, N));

  s->engineMsb(0x0f);
  s->engineLsb(0x3f);
  render(*s, buf, N);
  render(*s, buf, N);
  const int high = crossings(buf, N);
  printf("engine crossings low %d high %d, peak %d\n", low, high, peak(buf, N));
  TEST_ASSERT_GREATER_THAN(low, high);

  s->enable(false);   // CLSON low clears both latches
  render(*s, buf, N);
  s->enable(true);
  render(*s, buf, N);
  TEST_ASSERT_EQUAL_INT(0, peak(buf, N));
  delete s;
}

static double rms(const int16_t *b, int n) {
  double sum = 0;
  for (int i = 0; i < n; i++) {
    sum += (double)b[i] * b[i];
  }
  return sqrt(sum / n);
}

static double engineRms(PoleposSound &s, uint8_t msb, uint8_t lsb) {
  s.engineMsb(msb);
  s.engineLsb(lsb);
  render(s, buf, N);   // filters settle
  render(s, buf, N);
  return rms(buf, N);
}

// MAME (polepos_a.cpp) designs the engine filters for the machine's 48 kHz
// but runs them at 24 kHz: all their frequencies sit an octave lower. Then
// the engine gets quieter when the car slows in a curve (latches of a race:
// full speed 32 / 37, curve 23 / 05), as MAME's does.
static void test_engine_curve(void) {
  PoleposSound *s = fresh();
  s->enable(true);
  const double full = engineRms(*s, 0x32, 0x37), curve = engineRms(*s, 0x23, 0x05);
  printf("engine rms full speed %.1f, curve %.1f\n", full, curve);
  TEST_ASSERT_GREATER_THAN(curve * 1.2, full);
  delete s;
}

// MAME clamps the 52xx channel to 0 .. 1.5 V above vRef: no negative half
static void test_voice_clamp(void) {
  PoleposSound *s = fresh();
  static int16_t speech[RATE * 4];
  s->voiceWrite(1);
  render(*s, speech, RATE * 2);
  int low = 0;
  for (int i = 0; i < RATE * 2; i++) {
    low = speech[i] < low ? speech[i] : low;
  }
  TEST_ASSERT_EQUAL_INT(0, low);
  TEST_ASSERT_GREATER_THAN(50, peak(speech, RATE * 2));
  delete s;
}

// a 52xx command plays its sample (nibbles at 4 kHz, 6 output samples
// each) and then stops
static void test_voice(void) {
  PoleposSound *s = fresh();
  const uint8_t *rom = voiceRom.data();
  const int start = rom[0] | rom[0x10] << 8, end = rom[1] | rom[0x11] << 8;
  const int samples = (end - start) * 2 * 6;
  TEST_ASSERT_GREATER_THAN(0, samples);

  static int16_t speech[RATE * 4];
  const int n = samples + RATE / 2;
  TEST_ASSERT_LESS_THAN(RATE * 4, n);
  s->voiceWrite(1);
  render(*s, speech, n);

  int last = 0;
  for (int i = 0; i < n; i++) {
    if (speech[i]) {
      last = i;
    }
  }
  printf("voice 1: %d samples, peak %d\n", samples, peak(speech, samples));
  TEST_ASSERT_GREATER_THAN(50, peak(speech, samples));
  TEST_ASSERT_INT_WITHIN(12, samples, last);

  s->voiceWrite(0);   // no command: stays silent
  render(*s, buf, N);
  TEST_ASSERT_EQUAL_INT(0, peak(buf, N));
  delete s;
}

// all sources at full: the machine's mix stays within AUDIO_MAX
static void test_mix_range(void) {
  Arena::reserve(&polepos_arena_plan);
  machine = new polepos();
  machine->init(&input, frame_buffer, sprites, memory);
  machine->reset();
  machine->start();
  machine->start();

  machine->latchWrite(1, true);   // IOSEL: 54xx out of reset
  machine->latchWrite(2, true);   // CLSON
  uint8_t *wsg = memory + polepos::SNDRAM_OFS + 0x3c0;
  for (int v = 0; v < 8; v++) {
    wsg[v * 4 + 0] = 0x00;
    wsg[v * 4 + 1] = (uint8_t)(0x08 + v);
    wsg[v * 4 + 2] = 0xf0;
    wsg[v * 4 + 3] = 0xff;
    wsg[v * 4 + 0x23] = 0xf0 | (v & 7);
  }
  machine->ioWrite(0xa300, 0x3f);
  machine->ioWrite(0xa200, 0x3f);

  int16_t chunk[AUDIO_CHUNK];
  for (int i = 0; i < RATE / 10; i += AUDIO_CHUNK) {
    machine->renderAudio(chunk, AUDIO_CHUNK);   // 54xx boots
  }
  static const uint8_t N54_C[] = { 0x60, 0x06, 0x00, 0x00, 0x00, 0x00, 0x7f };
  machine->ioWrite(0x9100, 0x88);
  for (uint8_t b : N54_C) {
    machine->ioWrite(0x9000, b);
  }
  machine->ioWrite(0x9100, 0x84);
  machine->ioWrite(0x9000, 0x01);

  int p = 0;
  for (int i = 0; i < RATE; i += AUDIO_CHUNK) {
    machine->renderAudio(chunk, AUDIO_CHUNK);
    p = peak(chunk, AUDIO_CHUNK) > p ? peak(chunk, AUDIO_CHUNK) : p;
  }
  printf("mix peak %d\n", p);
  TEST_ASSERT_LESS_OR_EQUAL(AUDIO_MAX, p);
  TEST_ASSERT_GREATER_THAN(AUDIO_MAX / 2, p);
  delete machine;
  machine = nullptr;
}
#endif

int main(int, char **) {
  UNITY_BEGIN();
#ifdef HAVE_ROM
  Arena::init();
  Arena::reserve(&polepos_arena_plan);
  RUN_TEST(test_wsg_voice);
  RUN_TEST(test_wsg_one_speaker);
  RUN_TEST(test_engine);
  RUN_TEST(test_engine_curve);
  RUN_TEST(test_voice);
  RUN_TEST(test_voice_clamp);
  RUN_TEST(test_mix_range);
#endif
  return UNITY_END();
}
