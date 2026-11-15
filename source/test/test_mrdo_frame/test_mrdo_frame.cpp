#include <stdio.h>
#include <string.h>
#include <unity.h>

// Mr. Do runs its game in the vblank handler and draws a new screen there
// in one go (up to 39000 instructions). A frame may only run the CPU time
// of one frame: the rest of such a handler belongs to the next frames, as
// on the board. ROM headers come from romconv (./convert.sh mrdo); without
// them the tests are skipped.
#if __has_include("../../src/machines/mrdo/mrdo_rom1.h")
#define HAVE_ROM 1
#define ENABLE_MRDO
#include "../../src/emulation/lzma/LzmaDec.c"
#include "../../src/emulation/arena.cpp"
#include "../../src/emulation/blit.cpp"
#include "../../src/cpus/z80/Z80.c"
#include "../../src/emulation/sn76489.cpp"
#include "../../src/machines/tileaddr.cpp"
#define private public
#define protected public
// counts the instructions the machine steps
static uint32_t stepped;
static void countedStep(Z80 *z) {
  stepped++;
  StepZ80(z);
}
#define MRDO_Z80_TABLES_INCLUDED
#define StepZ80 countedStep
#include "../../src/machines/mappedZ80.cpp"
#include "../../src/machines/mrdo/mrdo.cpp"
#undef StepZ80
#undef private
#undef protected
#endif

void setUp(void) {}
void tearDown(void) {}

#ifdef HAVE_ROM
static const int WIDTH = 224;
static Input input;
static unsigned short frame_buffer[WIDTH * 8];
static sprite_S sprites[128];
static unsigned char memory[RAMSIZE];
static mrdo *machine;

static unsigned int keys;
unsigned int Input::buttons_get(void) { return keys; }
bool Input::demoSoundsOff(void) { return false; }
extern "C" {
unsigned char OpZ80_INL(unsigned short a) { return machine->opZ80(a); }
unsigned char OpPrefixZ80_INL(unsigned short a) { return machine->opZ80(a); }
unsigned char RdZ80(unsigned short a) { return machine->rdZ80(a); }
void WrZ80(unsigned short a, unsigned char v) { machine->wrZ80(a, v); }
unsigned char InZ80(unsigned short p) { return 0xff; }
void OutZ80(unsigned short p, unsigned char v) {}
void PatchZ80(Z80 *) {}
word LoopZ80(Z80 *) { return INT_NONE; }
}

static uint32_t crc32(uint32_t crc, const uint8_t *p, size_t n) {
  crc = ~crc;
  while (n--) {
    crc ^= *p++;
    for (int k = 0; k < 8; k++) crc = (crc >> 1) ^ (0xEDB88320u & (0u - (crc & 1)));
  }
  return ~crc;
}

static void boot(void) {
  if (machine) {
    return;
  }
  Arena::init();
  machine = new mrdo();
  machine->init(&input, frame_buffer, sprites, memory);
  machine->reset();
  machine->start();
}

// 9000 frames of attract mode: title, demo play, several screen draws
static const int FRAMES = 9000;
// Z80 at 4.1 MHz, 68402 cycles per frame, 4 cycles for the shortest opcode
static const uint32_t MAX_STEPS = 68402 / 4 + 1;

static void test_frame_work_is_bounded(void) {
  boot();
  uint32_t worst = 0, total = 0;
  for (int f = 0; f < FRAMES; f++) {
    stepped = 0;
    machine->run_frame();
    worst = stepped > worst ? stepped : worst;
    total += stepped;
  }
  printf("mrdo: worst frame %u instructions, %u per frame\n", worst, total / FRAMES);
  TEST_ASSERT_LESS_THAN_UINT32(MAX_STEPS, worst);

  // the wait for the next vblank (JR $) is not stepped
  TEST_ASSERT_LESS_THAN_UINT32(4000, total / FRAMES);
}

// the demo still plays: sprites on screen and both tile layers drawn
static void test_attract_plays(void) {
  boot();
  int spriteFrames = 0;
  uint32_t screens = 0, last = 0;
  for (int f = 0; f < FRAMES; f++) {
    machine->run_frame();
    int sprites = 0;
    for (int i = 0; i < 64; i++) {
      sprites += memory[0x1000 + i * 4 + 1] != 0;
    }
    spriteFrames += sprites > 2;

    // a screen draw rewrites most of the bg tile RAM
    const uint32_t h = crc32(0, memory + 0x400, 0x400);
    screens += f % 60 == 0 && h != last;
    last = f % 60 == 0 ? h : last;
  }
  printf("mrdo: %d frames with sprites, %u bg changes\n", spriteFrames, screens);
  TEST_ASSERT_GREATER_THAN(1000, spriteFrames);
  TEST_ASSERT_GREATER_THAN(5, screens);
}

// coin, start, then stick and fire for five minutes: the game must keep
// running (a handler that is re-entered while its tasks still run would
// crash it)
static void test_gameplay_keeps_running(void) {
  boot();
  uint32_t seed = 7;
  int stuck = 0, worstStuck = 0, sprites = 0;
  uint32_t last = 0;
  for (int f = 0; f < 18000; f++) {
    seed = seed * 1664525u + 1013904223u;
    keys = f % 1800 >= 60 && f % 1800 < 70 ? BUTTON_COIN : 0;
    keys |= f % 1800 >= 120 && f % 1800 < 130 ? BUTTON_START : 0;
    if (f % 1800 > 200) {
      static const unsigned int dirs[4] = {BUTTON_UP, BUTTON_DOWN, BUTTON_LEFT, BUTTON_RIGHT};
      keys |= dirs[(seed >> 20) & 3 & -(f % 16 < 12)] | ((f % 40 < 4) ? BUTTON_FIRE : 0);
    }
    machine->run_frame();

    // sprite RAM and tile RAM change while a game or the attract runs
    const uint32_t h = crc32(crc32(0, memory + 0x1000, 0x100), memory, 0x1000);
    stuck = h == last ? stuck + 1 : 0;
    worstStuck = stuck > worstStuck ? stuck : worstStuck;
    last = h;
    for (int i = 0; i < 64; i++) {
      sprites += memory[0x1000 + i * 4 + 1] != 0;
    }
  }
  keys = 0;
  printf("mrdo: longest still picture %d frames, sprite sum %d, PC %04x IFF %02x\n", worstStuck, sprites,
         machine->cpu[0].PC.W, machine->cpu[0].IFF);
  // the title screen stands still for 23 s (old frame loop: 1349 frames)
  TEST_ASSERT_LESS_THAN(1800, worstStuck);
}
#endif

int main(int, char **) {
  UNITY_BEGIN();
#ifdef HAVE_ROM
  RUN_TEST(test_frame_work_is_bounded);
  RUN_TEST(test_attract_plays);
  RUN_TEST(test_gameplay_keeps_running);
#endif
  return UNITY_END();
}
