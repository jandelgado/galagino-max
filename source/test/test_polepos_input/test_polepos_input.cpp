#include <stdio.h>
#include <string.h>
#include <unity.h>

// Pole Position controls: button mapping, the 53xx wheel count, and with
// the ROM headers (./convert.sh polepos) a coined race that steers.
#define ENABLE_POLEPOS
#include "../../src/input/buttons.h"
#if __has_include("../../src/machines/polepos/polepos_gfx.h")
#define HAVE_ROM 1
#define Z80_TABLES_INCLUDED
#include "../../src/emulation/lzma/LzmaDec.c"
#include "../../src/emulation/arena.cpp"
#include "../../src/emulation/blit.cpp"
#include "../../src/cpus/z80/Z80.c"
#include "../../src/emulation/z80_step.cpp"
#include "../../src/cpus/mb88xx/mb88xx.cpp"
#include "../../src/emulation/namco54.cpp"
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
#else
#include "../../src/emulation/namco51.cpp"
#include "../../src/machines/polepos/polepos_customs.cpp"
#endif

void setUp(void) {}
void tearDown(void) {}

static void test_map(void) {
  PoleposControls st;
  TEST_ASSERT_EQUAL_UINT8(ACCEL_FULL, poleposMapInput(BUTTON_FIRE, st).accel);
  TEST_ASSERT_EQUAL_UINT8(0, poleposMapInput(0, st).accel);
  TEST_ASSERT_EQUAL_UINT8(0, poleposMapInput(0, st).brake);
  TEST_ASSERT_EQUAL_UINT8(ACCEL_FULL, poleposMapInput(BUTTON_B, st).brake);

  // up toggles the gear on each press, down brakes while held
  TEST_ASSERT_FALSE(poleposMapInput(0, st).gear);
  TEST_ASSERT_TRUE(poleposMapInput(BUTTON_UP, st).gear);
  TEST_ASSERT_TRUE(poleposMapInput(BUTTON_UP, st).gear);
  TEST_ASSERT_TRUE(poleposMapInput(0, st).gear);
  TEST_ASSERT_FALSE(poleposMapInput(BUTTON_UP, st).gear);
  TEST_ASSERT_FALSE(poleposMapInput(0, st).gear);
  TEST_ASSERT_EQUAL_UINT8(ACCEL_FULL, poleposMapInput(BUTTON_DOWN, st).brake);
  TEST_ASSERT_FALSE(poleposMapInput(BUTTON_DOWN, st).gear);

  TEST_ASSERT_TRUE(poleposMapInput(BUTTON_EXTRA, st).coin);
  TEST_ASSERT_FALSE(poleposMapInput(0, st).coin);

  const uint8_t w = poleposMapInput(0, st).steer;
  TEST_ASSERT_EQUAL_UINT8((uint8_t)(w + STEER_STEP), poleposMapInput(BUTTON_RIGHT, st).steer);
  TEST_ASSERT_EQUAL_UINT8(w, poleposMapInput(BUTTON_LEFT, st).steer);
}

// one 53xx read session as the game starts it: the first byte is the wheel
static uint8_t readWheel(PoleposCustoms &c) {
  static const uint8_t READ_53 = 0x10 | 0x02 | 0x20;
  c.ctrlWrite(READ_53);
  return c.dataRead();
}

// the 8-bit count wraps; the game must still see one direction per turn
static void test_wheel_wrap(void) {
  PoleposCustoms c;
  PoleposControls st;
  c.reset();
  uint8_t last = readWheel(c);
  int moved = 0;
  for (int f = 0; f < 200; f++) {
    c.in = poleposMapInput(f < 100 ? BUTTON_RIGHT : BUTTON_LEFT, st);
    const uint8_t w = readWheel(c);
    const int8_t d = (int8_t)(w - last);
    last = w;
    moved += d;
    if (f < 100) {
      TEST_ASSERT_TRUE_MESSAGE(d >= 0, "right turn read as left");
    } else {
      TEST_ASSERT_TRUE_MESSAGE(d <= 0, "left turn read as right");
    }
    if (f == 99) {
      TEST_ASSERT_EQUAL_INT(100 * STEER_STEP, moved);
    }
  }
}

#ifdef HAVE_ROM
unsigned int keys;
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
static uint32_t frame;

static void create(void) {
  static bool arenaUp = false;
  if (!arenaUp) {
    Arena::init();
    arenaUp = true;
  }
  delete machine;
  Arena::reserve(&polepos_arena_plan);
  machine = new polepos();
  machine->init(&input, frame_buffer, sprites, memory);
  machine->reset();
  machine->start();
  machine->start();
  frame = 0;
  keys = 0;
}

static const uint32_t COIN_FRAME = 400, GAS_FRAME = 500, COIN_FRAMES = 5;

// coin, then gas held: the race is on (the road scrolls)
static void runRace(uint32_t to, bool gas, unsigned int steer, uint32_t steerFrom) {
  for (; frame < to; frame++) {
    keys = 0;
    if (frame >= COIN_FRAME && frame < COIN_FRAME + COIN_FRAMES) {
      keys |= BUTTON_EXTRA;
    }
    if (gas && frame >= GAS_FRAME) {
      keys |= BUTTON_FIRE;
    }
    if (frame >= steerFrom) {
      keys |= steer;
    }
    machine->run_frame();
  }
}

static uint16_t vscroll(void) {
  machine->publishVideo();
  machine->prepare_frame();
  return machine->render->video.roadVscroll;
}

static void test_race_starts(void) {
  create();
  runRace(900, true, 0, ~0u);
  const uint16_t a = vscroll();
  runRace(960, true, 0, ~0u);
  printf("gas: roadVscroll %04x -> %04x\n", a, vscroll());
  TEST_ASSERT_NOT_EQUAL(a, vscroll());

  create();
  runRace(900, false, 0, ~0u);
  const uint16_t b = vscroll();
  runRace(960, false, 0, ~0u);
  printf("no gas: roadVscroll %04x -> %04x\n", b, vscroll());
  TEST_ASSERT_EQUAL_HEX16(b, vscroll());
}

static uint16_t roadX(uint32_t to, unsigned int steer) {
  create();
  runRace(to, true, steer, to - 60);
  machine->publishVideo();
  machine->prepare_frame();
  return machine->render->video.roadX[100];
}

// x offset from the neutral run, the 10 bit offset wraps
static int sideOf(uint16_t x, uint16_t neutral) { return ((x - neutral + 0x200) & 0x3ff) - 0x200; }

// the road moves the other way under the car for left and right
static void test_steer(void) {
  const uint32_t AT = 1000;
  const uint16_t neutral = roadX(AT, 0), left = roadX(AT, BUTTON_LEFT), right = roadX(AT, BUTTON_RIGHT);
  printf("roadX[100] left %03x neutral %03x right %03x\n", left, neutral, right);
  TEST_ASSERT_TRUE(sideOf(left, neutral) * sideOf(right, neutral) < 0);
}

static polepos_video::Gear hudGear(void) {
  machine->publishVideo();
  machine->prepare_frame();
  return machine->render->video.gear;
}

// the gear box shows the game's gear: the lever's in a race
static void test_gear_race(void) {
  create();
  runRace(1000, true, 0, ~0u);
  TEST_ASSERT_EQUAL_UINT8(polepos_video::GEAR_LOW, hudGear());
  keys = BUTTON_UP | BUTTON_FIRE;
  machine->controls.high = false;
  machine->controls.upHeld = false;
  for (int i = 0; i < 3; i++, frame++) {
    machine->run_frame();
    keys = BUTTON_FIRE;
  }
  TEST_ASSERT_TRUE(machine->controls.high);
  TEST_ASSERT_EQUAL_UINT8(polepos_video::GEAR_HIGH, hudGear());
}

// and the demo car's in the attract, which shifts on its own
static void test_gear_attract(void) {
  create();
  bool seen[3] = {};
  for (; frame < 3000; frame++) {
    machine->run_frame();
    seen[hudGear()] = true;
  }
  TEST_ASSERT_FALSE(machine->controls.high);
  TEST_ASSERT_TRUE(seen[polepos_video::GEAR_LOW]);
  TEST_ASSERT_TRUE(seen[polepos_video::GEAR_HIGH]);
}

#ifdef LED_PIN
// LED state changes in 60 frames of gameLeds with the gas held
static int ledSteps(bool high) {
  create();
  keys = BUTTON_FIRE;
  machine->controls.high = high;
  CRGB leds[NUM_LEDS] = {}, last[NUM_LEDS] = {};
  int steps = 0;
  for (int f = 0; f < 60; f++) {
    machine->gameLeds(leds);
    steps += memcmp(leds, last, sizeof(leds)) != 0;
    memcpy(last, leds, sizeof(leds));
  }
  return steps;
}

// gas: a dot runs over the LEDs, three times faster in high gear; else the menu colours
static void test_leds(void) {
  TEST_ASSERT_EQUAL_INT(10, ledSteps(false));
  TEST_ASSERT_EQUAL_INT(30, ledSteps(true));
  keys = 0;
  CRGB leds[NUM_LEDS] = {};
  machine->gameLeds(leds);
  TEST_ASSERT_EQUAL_MEMORY(polepos::MENU_LEDS, leds, sizeof(leds));
}
#endif
#endif

int main(int, char **) {
  UNITY_BEGIN();
  RUN_TEST(test_map);
  RUN_TEST(test_wheel_wrap);
#ifdef HAVE_ROM
  RUN_TEST(test_race_starts);
  RUN_TEST(test_steer);
  RUN_TEST(test_gear_race);
  RUN_TEST(test_gear_attract);
#ifdef LED_PIN
  RUN_TEST(test_leds);
#endif
#endif
  return UNITY_END();
}
