#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unity.h>

// Faster, Harder, More Challenging Q*bert: lockstep of the qbert machine with
// the sqbert ROMs against MAME, as test_qbert_boot: SP and CRC32 of RAM
// 0000-2fff + video RAM at every NMI entry must equal the MAME capture
// (mame_ram.h: romconv/dev/qbert/ram_fixture.lua with NMI_PC=0xb2c2,
// ram_fixture.py ... sqbert) in attract and a 1-player game without stick
// input. Also proves the frame wait (sqbert::BOARD): no budget cuts. Skipped
// without the ROM header (./convert.sh sqbert) or the local capture.
#if __has_include("../../src/machines/sqbert/sqbert_rom.h") && __has_include("mame_ram.h")
#define HAVE_ROM 1
#define ENABLE_SQBERT
#include "../../src/emulation/lzma/LzmaDec.c"
#include "../../src/emulation/arena.cpp"
#include "../../src/cpus/m6502/m6502.c"
#include "../../src/emulation/votrax.cpp"
#include "../../src/machines/gottlieb/gottlieb_sound.cpp"
#include "../../src/cpus/i8086/i8086.cpp"
#define private public
#define protected public
#include "../../src/machines/gottlieb/gottlieb_machine.cpp"
#include "../../src/machines/qbert/qbert.cpp"
#include "../../src/machines/sqbert/sqbert.cpp"
#undef private
#undef protected
#include "mame_ram.h"
#endif

void setUp(void) {}
void tearDown(void) {}

#ifdef HAVE_ROM
static unsigned int keys;
unsigned int Input::buttons_get(void) { return keys; }
bool Input::demoSoundsOff(void) { return false; }

extern "C" void ResetZ80(Z80 *) {}

static Input input;
static unsigned short frame_buffer[240 * 8];
static sprite_S sprites[128];
static unsigned char memory[RAMSIZE];

static const int INPUT_DELAY = 1;

// one input change at a MAME NMI index (ram_fixture.lua SCRIPTS). MAME
// latches ioport changes at its next frame update: the game sees them one NMI
// after the script set them (INPUT_DELAY).
struct Step {
  int nmi;
  unsigned int keys;
};

static const Step GAME1[] = {{600, BUTTON_COIN}, {605, 0}, {660, BUTTON_START}, {665, 0}};
static uint32_t crc32(const uint8_t *p, size_t n, uint32_t c) {
  c = ~c;
  for (size_t i = 0; i < n; i++) {
    c ^= p[i];
    for (int k = 0; k < 8; k++) {
      c = (c >> 1) ^ (0xedb88320u & -(c & 1));
    }
  }
  return ~c;
}

// dead stack left out, as ram_fixture.py: NMI frame and stale copies below SP
static const int STALE = 0x40, NMI_FRAME = 6;

static uint32_t ramCrc(const uint8_t *ram, uint16_t sp) {
  static uint8_t copy[0x3000];
  memcpy(copy, ram, sizeof(copy));
  const int lo = sp > STALE ? sp - STALE : 0;
  const int hi = sp + NMI_FRAME < 0x3000 ? sp + NMI_FRAME : 0x3000;
  memset(copy + lo, 0, hi - lo);
  return crc32(ram + QBERT_VRAM, 0x400, crc32(copy, 0x3000, 0));
}

// one frame as ram_fixture.py diff reads it, in $TMPDIR (or /tmp)
static void dumpFrame(const uint8_t *ram, uint16_t sp, const char *name) {
  const char *dir = getenv("TMPDIR");
  char path[256];
  snprintf(path, sizeof(path), "%s/%s", dir ? dir : "/tmp", name);
  FILE *f = fopen(path, "wb");
  fwrite(&sp, 1, 2, f);
  fwrite(ram, 1, 0x3000, f);
  fwrite(ram + QBERT_VRAM, 1, 0x400, f);
  fclose(f);
}

static sqbert *boot(void) {
  static bool arenaReady = false;
  if (!arenaReady) {
    Arena::init();
    arenaReady = true;
  }
  Arena::reset();   // the previous scenario's machine is gone
  sqbert *m = new sqbert();
  m->init(&input, frame_buffer, sprites, memory);
  m->reset();
  m->start();
  m->start();
  keys = 0;
  m->run_frame();   // reset code up to the first frame wait
  return m;
}

static void lockstep(const char *name, const uint16_t *mameSp, const uint32_t *mame, int count,
                     const Step *steps, int nsteps) {
  sqbert *m = boot();

  // MAME's tap starts at its first frame_done: find which host NMI is index 0
  int offset = -1;
  for (int j = 0; j < 4 && offset < 0; j++) {
    m->enterNmi();
    if (i8086::SP() == mameSp[0] && ramCrc(memory, i8086::SP()) == mame[0]) {
      offset = j;
    } else {
      if (j == 0) {
        dumpFrame(memory, i8086::SP(), "sqbert_host_frame.bin");
      }
      m->runCpu();
    }
  }
  TEST_ASSERT_TRUE_MESSAGE(offset >= 0, "NMI 0 never matches MAME (host NMI 0 in $TMPDIR/sqbert_host_frame.bin)");
  m->runCpu();

  int s = 0;
  int32_t minLeft = qbert::BUDGET;
  for (int n = 1; n < count; n++) {
    while (s < nsteps && steps[s].nmi + INPUT_DELAY == n) {
      keys = steps[s++].keys;
    }
    m->enterNmi();
    if (i8086::SP() != mameSp[n] || ramCrc(memory, i8086::SP()) != mame[n]) {
      dumpFrame(memory, i8086::SP(), "sqbert_host_frame.bin");
      char msg[96];
      snprintf(msg, sizeof(msg), "%s: RAM differs at NMI %d ($TMPDIR/sqbert_host_frame.bin)", name, n);
      TEST_FAIL_MESSAGE(msg);
    }
    m->runCpu();
    if (m->budgetLeft < minLeft) {
      minLeft = m->budgetLeft;
    }
  }
  printf("%s: %d NMIs match, offset %d, traps %u, budget cuts %u, max budget used %d\n", name, count,
         offset, (unsigned)m->trapCount, (unsigned)m->budgetCuts, (int)(qbert::BUDGET - minLeft));
  TEST_ASSERT_EQUAL_UINT32(0, m->trapCount);
  TEST_ASSERT_EQUAL_UINT32(0, m->budgetCuts);
  delete m;
}

static void test_lockstep_attract(void) {
  lockstep("attract", MAME_SP_ATTRACT, MAME_RAM_ATTRACT, 7200, nullptr, 0);
}

static void test_lockstep_game1(void) {
  lockstep("game1", MAME_SP_GAME1, MAME_RAM_GAME1, 7200, GAME1, 4);
}
#endif

int main(int argc, char **argv) {
  UNITY_BEGIN();
#ifdef HAVE_ROM
  RUN_TEST(test_lockstep_attract);
  RUN_TEST(test_lockstep_game1);
#endif
  return UNITY_END();
}
