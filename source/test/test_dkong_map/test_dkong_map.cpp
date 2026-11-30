#include <stdio.h>
#include <string.h>
#include <unity.h>

// Donkey Kong and Donkey Kong Jr. with its plain ROM and RAM served by the shared memory map
// (mappedZ80): each game must do exactly what it did with its own address
// compare chains. RAM, CPU and sound registers hash to the values recorded
// with the old handlers, in attract and with coin, start, stick and fire
// input. ROM headers come from romconv; without them the tests are skipped.
#if __has_include("../../src/machines/dkong/dkong_rom1.h") && \
    __has_include("../../src/machines/dkongjr/dkongjr_rom1.h")
#define HAVE_ROM 1
#define ENABLE_DKONG
#define ENABLE_DKONGJR
#include "../../src/emulation/lzma/LzmaDec.c"
#include "../../src/emulation/arena.cpp"
#include "../../src/emulation/blit.cpp"
#include "../../src/cpus/z80/Z80.c"
#include "../../src/cpus/i8048/i8048.c"
#include "../../src/machines/tileaddr.cpp"
#define private public
#define protected public
#include "../../src/machines/mappedZ80.cpp"
#include "../../src/machines/dkong/dkong.cpp"
#include "../../src/machines/dkongjr/dkongjr.cpp"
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
static dkong *machine;
static unsigned int keys;
static const int CPUS = 1;

unsigned int Input::buttons_get(void) { return keys; }
bool Input::demoSoundsOff(void) { return false; }
#ifdef MAP_PROBE
static uint32_t probe[CPUS][3][64];
#define PROBE(k) probe[machine->current_cpu % CPUS][k][a >> 10]++
#elif defined(MAP_SHARE)
static uint64_t shareTotal, shareMapped;
static void tally(int k, unsigned short a) {
  const Z80Map *m = ((mappedZ80 *)machine)->z80Map;
  shareTotal++;
  shareMapped += (k == 0 ? m->fetchPage(a) != 0 : k == 1 ? m->readPage(a) != 0 : m->writePage(a) != 0);
}
#define PROBE(k) tally(k, a)
#else
#define PROBE(k)
#endif
extern "C" {
unsigned char OpZ80_INL(unsigned short a) { PROBE(0); return machine->opZ80(a); }
unsigned char OpPrefixZ80_INL(unsigned short a) { PROBE(1); return machine->opPrefixZ80(a); }
unsigned char RdZ80(unsigned short a) { PROBE(1); return machine->rdZ80(a); }
void WrZ80(unsigned short a, unsigned char v) { PROBE(2); machine->wrZ80(a, v); }
unsigned char InZ80(unsigned short p) { return machine->inZ80(p); }
void OutZ80(unsigned short p, unsigned char v) { machine->outZ80(p, v); }
void PatchZ80(Z80 *) {}
word LoopZ80(Z80 *) { return INT_NONE; }
void i8048_port_write(i8048_state_S *s, unsigned char p, unsigned char v) { machine->wrI8048_port(s, p, v); }
unsigned char i8048_port_read(i8048_state_S *s, unsigned char p) { return machine->rdI8048_port(s, p); }
unsigned char i8048_xdm_read(i8048_state_S *s, unsigned char a) { return machine->rdI8048_xdm(s, a); }
void i8048_xdm_write(i8048_state_S *, unsigned char, unsigned char) {}
unsigned char i8048_rom_read(i8048_state_S *s, unsigned short a) { return machine->rdI8048_rom(s, a); }
}

// FNV-1a
static uint32_t hash(uint32_t h, const void *p, uint32_t n) {
  const uint8_t *b = (const uint8_t *)p;
  for (uint32_t i = 0; i < n; i++) {
    h = (h ^ b[i]) * 16777619u;
  }
  return h;
}

// the machine's lifecycle as emulation_start() runs it
template <class M> static M *boot(const ArenaPlan *plan) {
  static bool arena = false;
  if (!arena) {
    Arena::init();
    arena = true;
  }
  delete machine;
  machine = nullptr;
  Arena::reset();  // as the menu does between games
  if (plan) {
    Arena::reserve(plan);
  }
  M *m = new M();
  machine = m;
  machine->init(&input, frame_buffer, sprites, memory);
  machine->reset();
  machine->start();
  machine->start();
  return m;
}

// RAM, sound registers and CPU registers after `frames` frames
template <class M> static uint32_t run(const ArenaPlan *plan, int frames, bool play) {
  M *m = boot<M>(plan);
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

  uint32_t h = 2166136261u;
  for (int c = 0; c < CPUS; c++) {
    h = hash(h, &machine->cpu[c], offsetof(Z80, R) + 1);
  }
  h = hash(h, memory, sizeof(memory));
  // emulated state only: rom_direct is a host pointer
  h = hash(h, &m->cpu_8048, offsetof(i8048_state_S, rom_direct));
  h = hash(h, m->dkong_audio_transfer_buffer, sizeof(m->dkong_audio_transfer_buffer));
  const uint8_t state[] = {m->dkong_sfx_index, m->dkong_audio_wptr, m->irq_enable[0]};
  h = hash(h, state, sizeof(state));
  (void)m;
  return hash(h, machine->soundregs, sizeof(machine->soundregs));
}

template <class M>
static void check(const char *name, const ArenaPlan *plan, int frames, bool play, uint32_t expect) {
#ifdef MAP_PROBE
  memset(probe, 0, sizeof(probe));
#endif
  const uint32_t h = run<M>(plan, frames, play);
  printf("%s %d frames%s: hash 0x%08x, started %d\n", name, frames, play ? " play" : "", h,
         machine->game_started);
#ifdef MAP_PROBE
  for (int c = 0; c < CPUS; c++) {
    for (int k = 0; k < 3; k++) {
      printf("probe %s cpu %d kind %d:", name, c, k);
      for (int p = 0; p < 64; p++) {
        if (probe[c][k][p]) {
          printf(" %04x=%u", p << 10, probe[c][k][p]);
        }
      }
      printf("\n");
    }
  }
#else
#ifdef MAP_SHARE
  printf("share %s%s: %.1f %%\n", name, play ? " play" : "", 100.0 * shareMapped / shareTotal);
  shareTotal = shareMapped = 0;
#endif
  TEST_ASSERT_EQUAL_HEX32(expect, h);
  TEST_ASSERT_TRUE(machine->game_started);
#endif
}

static void test_dkong(void) {
  check<dkong>("dkong", nullptr, 6000, false, 0x15bc5a7f);
  check<dkong>("dkong", nullptr, 12000, true, 0xfe86c0e7);
}

static void test_dkongjr(void) {
  check<dkongjr>("dkongjr", nullptr, 6000, false, 0x636fdf96);
  check<dkongjr>("dkongjr", nullptr, 12000, true, 0xb40f1d36);
}

// MAME picks a tile's color by its native row / 4 (dkong_bg_tile_info): on
// the panel that is column 29 - col. Donkey Kong Jr.'s color codes differ
// between groups 0-2 and 3-7 in native column 3 (panel row 5).
static void test_jr_tile_colors(void) {
  dkongjr *jr = boot<dkongjr>(nullptr);
  jr->gfx_bank = 0;
  const unsigned short (*cells)[8] = jr->dkongjr_tilemap.data();
  int code = 0;
  while (code == 0x10 || !(cells[code][0] | cells[code][3] | cells[code][7])) {
    code++;
  }
  memset(memory + 0x1400, code, 0x400);

  static const short ROW = 5, COLS = 28, STRIP_W = 224, BANKS = 4;
  int drawn = 0;
  for (int bank = 0; bank < BANKS; bank++) {
    jr->palette_bank = bank;
    memset(frame_buffer, 0, sizeof(frame_buffer));
    machine->render_row(ROW);
    const unsigned short (*colors)[4] = jr->dkongjr_colormap.data()[bank];
    for (int col = 0; col < COLS; col++) {
      const unsigned short *want = colors[(ROW - 2) + 32 * ((29 - col) / 4)];
      for (int i = 0; i < 64; i++) {
        const unsigned short px = frame_buffer[(i / 8) * STRIP_W + 8 * col + i % 8];
        if (!px) {
          continue;
        }
        drawn++;
        TEST_ASSERT_TRUE_MESSAGE(px == want[1] || px == want[2] || px == want[3], "tile color group");
      }
    }
  }
  TEST_ASSERT_TRUE(drawn > 0);
}

#include "../frame_trace.h"

// Donkey Kong Jr.'s recorded frames hold every sprite flip and sprites off
// both edges, but only tile bank 0, palette banks 0 and 1 and the screen
// flip latch set: this run forces both tile banks, all four palette banks
// and both flip latch values. From hashed frame 20 (frame 524, in play) on.
static void forceDkongjr(machineBase *m, int n) {
  if (n < 20) {
    return;
  }
  dkongjr *jr = static_cast<dkongjr *>(m);
  jr->gfx_bank = n & 1;
  jr->palette_bank = (n >> 1) & 3;
  jr->flip_screen = (n >> 3) & 1 ? 0 : 1;
}

// rendered frames, recorded before the shared blit code
static void test_frames(void) {
  boot<dkong>(nullptr);
  checkFrames("dkong", machine, frame_buffer, keys, 0x6764279b);
  boot<dkongjr>(nullptr);
  checkFrames("dkongjr", machine, frame_buffer, keys, 0x10a51e2a);
  boot<dkongjr>(nullptr);
  checkFrames("dkongjr forced", machine, frame_buffer, keys, 0x93e186b2, forceDkongjr);
}

#ifdef LED_PIN
#include "../led_trace.h"

// LED colors per frame and menu colors, recorded before the LED helpers
static void test_leds(void) {
  boot<dkong>(nullptr);
  checkLeds("dkong", machine, keys, dkong::MENU_LEDS, 0xdbad74d9, 0x01b26af4);
}
#endif
#endif

int main(int, char **) {
  UNITY_BEGIN();
#ifdef HAVE_ROM
  RUN_TEST(test_dkong);
  RUN_TEST(test_dkongjr);
  RUN_TEST(test_jr_tile_colors);
  RUN_TEST(test_frames);
#ifdef LED_PIN
  RUN_TEST(test_leds);
#endif
#endif
  return UNITY_END();
}
