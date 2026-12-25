#include <stdio.h>
#include <string.h>
#include <unity.h>

// Gyruss (main Z80, sub 6809, audio Z80, 8039 drums) with its Z80 memory
// served by the shared memory map (mappedZ80). The main side (main Z80
// and 6809 registers, video, work and shared RAM, latches) hashes to the
// values recorded with the old handlers, in attract and with coin, start,
// stick and fire input: the main CPU reads nothing the audio CPU writes,
// so running the audio Z80 interleaved leaves it unchanged. The audio side
// runs on the emulation core now (before: a free running task on the video
// core); its tests check that it processes the main CPU's commands. ROM
// headers come from romconv; without them the tests are skipped.
#if __has_include("../../src/machines/gyruss/gyruss_rom_main.h")
#define HAVE_ROM 1
#define ENABLE_GYRUSS
#include "../../src/emulation/lzma/LzmaDec.c"
#include "../../src/emulation/arena.cpp"
#include "../../src/emulation/blit.cpp"
#include "../../src/cpus/z80/Z80.c"
#include "../../src/cpus/m6809/m6809.c"
#include "../../src/cpus/i8048/i8048.c"
#include "../../src/emulation/ay8910.cpp"
#define private public
#define protected public
#include "../../src/machines/mappedZ80.cpp"
#include "../../src/machines/gyruss/gyruss.cpp"
#undef private
#undef protected
#endif

void setUp(void) {}
void tearDown(void) {}

#ifdef HAVE_ROM
static Input input;
static unsigned short frame_buffer[256 * 8];
static sprite_S sprites[128];
static unsigned char memory[RAMSIZE];
static gyruss *machine;
static unsigned int keys;

unsigned int Input::buttons_get(void) { return keys; }
bool Input::demoSoundsOff(void) { return false; }

#ifdef MAP_PROBE
static uint32_t probe[2][3][64];
#define PROBE(k) probe[machine->current_cpu & 1][k][a >> 10]++
#else
#define PROBE(k)
#endif
// audio CPU: fetches per PC (wait loop profile) and AY register writes
static uint32_t audioFetch[0x10000];
static uint32_t ayWrites, audioOffRom, outHash;


extern "C" {
unsigned char OpZ80_INL(unsigned short a) {
  PROBE(0);
  if (machine->current_cpu == 1) {
    audioFetch[a]++;
    audioOffRom += a >= 0x4000;  // ROM 0000-3FFF
  }
  return machine->opZ80(a);
}
unsigned char OpPrefixZ80_INL(unsigned short a) { PROBE(1); return machine->opPrefixZ80(a); }
unsigned char RdZ80(unsigned short a) { PROBE(1); return machine->rdZ80(a); }
void WrZ80(unsigned short a, unsigned char v) { PROBE(2); machine->wrZ80(a, v); }
unsigned char InZ80(unsigned short p) { return machine->inZ80(p); }
// FNV-1a
static uint32_t hash(uint32_t h, const void *p, uint32_t n);

// the audio CPU's output in order: AY data writes and drum commands
void OutZ80(unsigned short p, unsigned char v) {
  const uint8_t port = p & 0xff;
  const bool ayData = port <= 0x12 && (port & 3) == 2;
  ayWrites += ayData;
  if (ayData || port == 0x14 || port == 0x18) {
    const uint8_t event[] = {port, v};
    outHash = hash(outHash, event, sizeof(event));
  }
  machine->outZ80(p, v);
}
void PatchZ80(Z80 *) {}
word LoopZ80(Z80 *) { return INT_NONE; }
}
unsigned char m6809_read(m6809_state *s, uint16_t a) { return machine->m6809_read(s, a); }
unsigned char m6809_read_opcode(m6809_state *s, uint16_t a) { return machine->m6809_read_opcode(s, a); }
void m6809_write(m6809_state *s, uint16_t a, uint8_t v) { machine->m6809_write(s, a, v); }
void i8048_port_write(i8048_state_S *s, unsigned char p, unsigned char v) { machine->wrI8048_port(s, p, v); }
unsigned char i8048_port_read(i8048_state_S *s, unsigned char p) { return machine->rdI8048_port(s, p); }
unsigned char i8048_xdm_read(i8048_state_S *s, unsigned char a) { return machine->rdI8048_xdm(s, a); }
void i8048_xdm_write(i8048_state_S *, unsigned char, unsigned char) {}
unsigned char i8048_rom_read(i8048_state_S *s, unsigned short a) { return machine->rdI8048_rom(s, a); }

// FNV-1a
static uint32_t hash(uint32_t h, const void *p, uint32_t n) {
  const uint8_t *b = (const uint8_t *)p;
  for (uint32_t i = 0; i < n; i++) {
    h = (h ^ b[i]) * 16777619u;
  }
  return h;
}

// the machine's lifecycle as emulation_start() runs it
static void boot() {
  static bool arena = false;
  if (!arena) {
    Arena::init();
    arena = true;
  }
  delete machine;
  machine = nullptr;
  Arena::reset();
  machine = new gyruss();
  machine->init(&input, frame_buffer, sprites, memory);
  machine->reset();
  machine->start();
  machine->start();
}

static void runFrames(int frames, bool play) {
  uint32_t seed = 3;
  for (int f = 0; f < frames; f++) {
    keys = 0;
    if (play) {
      seed = seed * 1664525u + 1013904223u;
      static const unsigned int dirs[4] = {BUTTON_UP, BUTTON_DOWN, BUTTON_LEFT, BUTTON_RIGHT};
      keys = f % 2400 >= 400 && f % 2400 < 410 ? BUTTON_COIN : 0;
      keys |= f % 2400 >= 500 && f % 2400 < 510 ? BUTTON_START : 0;
      keys |= f % 2400 > 600 ? dirs[(seed >> 20) & 3] : 0;
      keys |= f % 2400 > 600 && ((seed >> 24) & 3) == 0 ? BUTTON_FIRE : 0;
    }
    machine->run_frame();
  }
  keys = 0;
}

// main side only: the audio CPU's RAM and the AY registers are left out
static uint32_t mainHash() {
  uint32_t h = 2166136261u;
  h = hash(h, &machine->cpu[0], offsetof(Z80, R) + 1);
  const m6809_state &c = machine->sub_cpu;
  const uint8_t r8[] = {c.A, c.B, c.DP, c.CC, c.irq_pending, c.firq_pending, c.nmi_pending, c.nmi_armed, c.halted};
  const uint16_t r16[] = {c.X, c.Y, c.U, c.S, c.PC};
  h = hash(h, r8, sizeof(r8));
  h = hash(h, r16, sizeof(r16));
  h = hash(h, memory, gyruss::AUDIO_RAM);
  h = hash(h, machine->sub_ram, sizeof(machine->sub_ram));
  h = hash(h, machine->shared_ram, sizeof(machine->shared_ram));
  h = hash(h, machine->irq_enable, sizeof(machine->irq_enable));
  h = hash(h, &machine->flip_screen, sizeof(machine->flip_screen));
  h = hash(h, &machine->scanline_counter, sizeof(machine->scanline_counter));
  h = hash(h, (const void *)&machine->sound_latch, sizeof(machine->sound_latch));
  return h;
}

// one rendered screen: every strip the video core would send
static uint32_t videoHash() {
  static const short ROWS = 36;
  uint32_t h = 2166136261u;
  machine->prepare_frame();
  for (short row = 0; row < ROWS; row++) {
    memset(frame_buffer, 0, sizeof(frame_buffer));
    machine->render_row(row);
    h = hash(h, frame_buffer, sizeof(frame_buffer));
  }
  return h;
}

static void check(int frames, bool play, uint32_t expect, uint32_t expectVideo) {
#ifdef MAP_PROBE
  memset(probe, 0, sizeof(probe));
#endif
  boot();
  runFrames(frames, play);
  const uint32_t h = mainHash();
  const uint32_t v = videoHash();
  printf("gyruss %d frames%s: hash 0x%08x, video 0x%08x, started %d\n", frames, play ? " play" : "", h, v,
         machine->game_started);
#ifdef MAP_PROBE
  for (int c = 0; c < 2; c++) {
    for (int k = 0; k < 3; k++) {
      printf("probe cpu %d kind %d:", c, k);
      for (int p = 0; p < 64; p++) {
        if (probe[c][k][p]) {
          printf(" %04x=%u", p << 10, probe[c][k][p]);
        }
      }
      printf("\n");
    }
  }
#else
  TEST_ASSERT_EQUAL_HEX32(expect, h);
  TEST_ASSERT_EQUAL_HEX32(expectVideo, v);
  TEST_ASSERT_TRUE(machine->game_started);
#endif
}

static void test_main_side(void) {
  check(6000, false, 0xa73f3a63, 0x010610b2);
  check(12000, true, 0x7b96183c, 0xe04f4cb2);
}

// The audio Z80 runs its program (never off the ROM), takes the main CPU's
// commands (the held IRQ is taken) and writes the AY registers in attract
// (demo sounds on) and play. Prints the hottest fetch addresses: a wait
// loop shows up there.
// Output hashes recorded with every wait loop pass stepped: the skip must
// leave the stream unchanged (its timing moves by a few instructions).
static void test_audio_side(void) {
  static const int FRAMES = 3000;
  static const uint32_t expect[2] = {0xd4f96ac6, 0x85b5ae31};
  for (int play = 0; play < 2; play++) {
    memset(audioFetch, 0, sizeof(audioFetch));
    ayWrites = audioOffRom = 0;
    outHash = 2166136261u;
    boot();
    runFrames(FRAMES, play);

    uint64_t total = 0;
    for (uint32_t a = 0; a < 0x10000; a++) {
      total += audioFetch[a];
    }
    printf("audio %s: %llu fetches per frame, %u AY writes per frame\n", play ? "play" : "attract",
           (unsigned long long)(total / FRAMES), ayWrites / FRAMES);
    for (int top = 0; top < 8; top++) {
      uint32_t best = 0;
      for (uint32_t a = 1; a < 0x10000; a++) {
        best = audioFetch[a] > audioFetch[best] ? a : best;
      }
      printf("  pc %04x %4.1f %%\n", best, 100.0 * audioFetch[best] / total);
      audioFetch[best] = 0;
    }
    printf("audio %s output hash 0x%08x\n", play ? "play" : "attract", outHash);
    TEST_ASSERT_EQUAL_HEX32(expect[play], outHash);
    TEST_ASSERT_EQUAL_UINT32(0, audioOffRom);
    TEST_ASSERT_GREATER_THAN_UINT32(FRAMES, ayWrites);
    TEST_ASSERT_FALSE(machine->sound_irq);
  }
}

#include "../audio_range.h"
#include "../frame_trace.h"

// The game flips sprites every way and moves them off the left, right and
// bottom edge, but never flips a tile: this run forces every tile flip
// combination in color RAM.
static void forceTileFlips(machineBase *, int n) {
  for (int a = 0; a < 0x400; a++) {
    memory[gyruss::CRAM + a] = (memory[gyruss::CRAM + a] & 0x3f) | (n & 3) << 6;
  }
}

// rendered frames, recorded before the shared blit code; re-recorded when
// the priority tiles (color RAM bit 0x10) moved over the sprites
static void test_frames(void) {
  boot();
  checkFrames("gyruss", machine, frame_buffer, keys, 0x658af69a);
  boot();
  checkFrames("gyruss forced", machine, frame_buffer, keys, 0x82179b9d, forceTileFlips);
}

static void test_audio_range(void) {
  boot();
  checkAudioRange(machine, machine->ay);
}
#endif

int main(int, char **) {
  UNITY_BEGIN();
#ifdef HAVE_ROM
  RUN_TEST(test_main_side);
  RUN_TEST(test_audio_side);
  RUN_TEST(test_audio_range);
  RUN_TEST(test_frames);
#endif
  return UNITY_END();
}
