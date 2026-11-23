#include <stdio.h>
#include <string.h>
#include <unity.h>

// Road Fighter (sound Z80) with its plain ROM and RAM served by the shared memory map
// (mappedZ80): each game must do exactly what it did with its own address
// compare chains. RAM, CPU and sound registers hash to the values recorded
// with the old handlers, in attract and with coin, start, stick and fire
// input. ROM headers come from romconv; without them the tests are skipped.
#if __has_include("../../src/machines/roadfighter/roadfighter_rom_main.h")
#define HAVE_ROM 1
#define ENABLE_ROADFIGHTER
#include "../../src/emulation/lzma/LzmaDec.c"
#include "../../src/emulation/arena.cpp"
#include "../../src/cpus/z80/Z80.c"
#include "../../src/cpus/m6809/m6809.c"
#include "../../src/emulation/sn76489.cpp"
#include "../../src/emulation/blit.cpp"
#define private public
#define protected public
#include "../../src/machines/mappedZ80.cpp"
#include "../../src/machines/roadfighter/roadfighter.cpp"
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
static roadfighter *machine;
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
unsigned char m6809_read(m6809_state *s, uint16_t a) { return machine->m6809_read(s, a); }
unsigned char m6809_read_opcode(m6809_state *s, uint16_t a) { return machine->m6809_read_opcode(s, a); }
void m6809_write(m6809_state *s, uint16_t a, uint8_t v) { machine->m6809_write(s, a, v); }
extern "C" {
unsigned char OpZ80_INL(unsigned short a) { PROBE(0); return machine->opZ80(a); }
unsigned char OpPrefixZ80_INL(unsigned short a) { PROBE(1); return machine->opPrefixZ80(a); }
unsigned char RdZ80(unsigned short a) { PROBE(1); return machine->rdZ80(a); }
void WrZ80(unsigned short a, unsigned char v) { PROBE(2); machine->wrZ80(a, v); }
unsigned char InZ80(unsigned short p) { return machine->inZ80(p); }
void OutZ80(unsigned short p, unsigned char v) { machine->outZ80(p, v); }
void PatchZ80(Z80 *) {}
word LoopZ80(Z80 *) { return INT_NONE; }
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
  // registers only: m6809_state also holds an Arena pointer
  const m6809_state &c = m->main_cpu;
  const uint32_t regs[] = {c.A, c.B, c.X, c.Y, c.U, c.S, c.PC, c.DP, c.CC, (uint32_t)c.total_cycles,
                           c.irq_pending, c.firq_pending, c.nmi_pending, c.halted};
  h = hash(h, regs, sizeof(regs));
  h = hash(h, m->snd_ram, m->SND_RAM_BYTES);
  h = hash(h, &m->sn, sizeof(m->sn));
  const uint32_t state[] = {m->sound_latch, m->sn_latch, (uint32_t)m->snd_icnt, (uint32_t)m->dac_sample,
                            m->irq_mask, m->gear_state};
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

static void test_roadfighter(void) {
  check<roadfighter>("roadfighter", nullptr, 6000, false, 0x11bc220c);
  check<roadfighter>("roadfighter", nullptr, 12000, true, 0x5bfddf44);
}

#include "../frame_trace.h"

// The recorded frames have flip_screen set in 101 of 120, every row
// starting inside a tile, flipped tiles, sprites over the bottom edge and
// its wrap to the top (2), none over the left / right edge, flips x 125,
// y 2, xy 1665 of 1792.

// Forced sprites, after boot: every used slot gets flip bits and color
// cycled independently, sprite 0 moves over the left and right edge and
// over the bottom / top wrap with its own flip, color and code.
static void forceSprites(machineBase *m, int n) {
  if (n < 20) {
    return;
  }
  roadfighter *r = (roadfighter *)m;
  r->vblank.publish([n](roadfighter::VideoState &v) {
    for (int offs = 4; offs < 0xc0; offs += 4) {
      uint8_t *s = v.spr + offs;
      if ((s[0] | s[1] | s[2] | s[3]) == 0) {
        continue;
      }
      const int i = offs >> 2;
      s[0] = (uint8_t)((s[0] & 0x20) | ((i + n) & 3) << 6 | ((i + n / 4) & 15));
    }
    // panel x = sy_raw - 17, panel y = sx + 16 (and sx - 240)
    static const uint8_t SY[5] = {10, 232, 120, 100, 60};
    static const uint8_t SX[5] = {100, 120, 250, 245, 90};
    const int p = n % 5;
    v.spr[0] = (uint8_t)(((n / 5) & 3) << 6 | ((n / 2) & 1) << 5 | ((n * 3) & 15));
    v.spr[1] = SY[p];
    v.spr[2] = (uint8_t)(n * 7);
    v.spr[3] = SX[p];
  });
}

// Forced tiles, after boot: color and flip bits of every tile cycled,
// per row scroll values with every fine offset, flip_screen now and then.
static void forceTiles(machineBase *m, int n) {
  if (n < 20) {
    return;
  }
  roadfighter *r = (roadfighter *)m;
  r->vblank.publish([n](roadfighter::VideoState &v) {
    for (int i = 0; i < 0x800; i++) {
      v.cram[i] = (uint8_t)((v.cram[i] & 0xe0) | ((i / 3 + n) & 1) << 4 | ((i + n) & 15));
    }
    for (int row = 0; row < 32; row++) {
      const int sx = (v.scroll[2 * row] | (v.scroll[2 * row + 1] & 1) << 8) + n * 13 + row * 5;
      v.scroll[2 * row] = (uint8_t)sx;
      v.scroll[2 * row + 1] = (uint8_t)((sx >> 8) & 1);
    }
    v.flip_screen = (uint8_t)((n / 9) & 1);
  });
}

// rendered frames, recorded before the shared blit code; frames with
// flip_screen 0 again after the tilemap flip fix
static void test_frames(void) {
  boot<roadfighter>(nullptr);
  checkFrames("roadfighter", machine, (uint16_t *)frame_buffer, keys, 0x990f8943);
  boot<roadfighter>(nullptr);
  checkFrames("roadfighter sprites", machine, (uint16_t *)frame_buffer, keys, 0x417baead, forceSprites);
  boot<roadfighter>(nullptr);
  checkFrames("roadfighter tiles", machine, (uint16_t *)frame_buffer, keys, 0xfd41a926, forceTiles);
}
#endif

int main(int, char **) {
  UNITY_BEGIN();
#ifdef HAVE_ROM
  RUN_TEST(test_roadfighter);
  RUN_TEST(test_frames);
#endif
  return UNITY_END();
}
