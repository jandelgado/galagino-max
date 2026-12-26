#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unity.h>

// Boots the real Jumping Jack ROMs on the host through the machine class
// (docastle board, dorunrun maps, ROT270): CRTC setup, latch handshake, DIPs,
// coin and start, idle loop skip. Writes frames to $TMPDIR/jjack_*.ppm. ROM
// headers come from romconv (./convert.sh jjack): without them the test is
// skipped.
#if __has_include("../../src/machines/jjack/jjack_main_rom.h")
#define HAVE_ROM 1
#define ENABLE_JJACK
#include "../../src/emulation/lzma/LzmaDec.c"
#include "../../src/emulation/arena.cpp"
#include "../../src/emulation/sn76489.cpp"
#include "../../src/cpus/z80/Z80.c"
#define Z80_TABLES_INCLUDED
#include "../../src/emulation/z80_step.cpp"
// tests read latch and idle state
#define private public
#define protected public
#include "../../src/machines/mappedZ80.cpp"
#include "../../src/machines/docastle/docastle.cpp"
#include "../../src/machines/jjack/jjack.cpp"
#undef private
#undef protected
#endif

void setUp(void) {}
void tearDown(void) {}

#ifdef HAVE_ROM
static unsigned int keys;
unsigned int Input::buttons_get(void) { return keys; }

static jjack *machine;
static uint32_t frame;

// opcode fetches since boot per CPU: all, and at the Variant idle PCs
static uint32_t fetches[2], idleFetches[2];

// MC6845 registers as the main CPU programs them (OUT (0),reg / OUT (2),v)
static uint8_t crtcReg, crtc[18];

extern "C" {
unsigned char OpZ80_INL(unsigned short a) {
  const bool slave = machine->current_cpu == SLAVE_CPU;
  fetches[slave]++;
  const docastle::Variant &v = machine->variant;
  if (slave ? a == v.slaveIdlePc : a == v.mainIdlePc || a == v.mainPollPc) {
    idleFetches[slave]++;
  }
  return machine->opZ80(a);
}
unsigned char OpPrefixZ80_INL(unsigned short a) { return machine->opZ80(a); }
unsigned char RdZ80(unsigned short a) { return machine->rdZ80(a); }
void WrZ80(unsigned short a, unsigned char v) { machine->wrZ80(a, v); }
unsigned char InZ80(unsigned short p) { return 0xff; }
void OutZ80(unsigned short p, unsigned char v) {
  if ((p & 0xff) == 0) {
    crtcReg = v & 0x1f;
  } else if ((p & 0xff) == 2 && crtcReg < sizeof(crtc)) {
    crtc[crtcReg] = v;
  }
}
void PatchZ80(Z80 *) {}
word LoopZ80(Z80 *) { return INT_NONE; }
}

static Input input;
static unsigned short frame_buffer[224 * 8];
static sprite_S sprites[128];
static unsigned char memory[RAMSIZE];
static uint16_t screen[288][224];

static const uint32_t ATTRACT_FRAMES = 1500;
static const uint32_t COIN_FRAME = 1550;
static const uint32_t START_FRAME = 1610;
static const uint32_t PRESS_FRAMES = 5;
// a coin button held as on the device: the game rejects a coin input longer
// than ~10 frames (coin jam), the board pulses the rising edge
static const uint32_t COIN_HOLD_FRAMES = 30;
static const uint32_t GAME_FRAME = 1800;

static const int AUDIO_CHUNKS = 6;  // Audio::transmit() per screen

static void boot(void) {
  static bool booted = false;
  if (booted) {
    return;
  }
  booted = true;
  Arena::init();
  Arena::reserve(&jjack_arena_plan);  // like switchTo()
  machine = new jjack();
  machine->init(&input, frame_buffer, sprites, memory);
  machine->reset();
  machine->start();
  machine->start();
}

static uint32_t waitFrames, maxWaitFrames;

// one 60 Hz frame as main.cpp drives it; returns the audio peak
static int32_t runFrame(void) {
  machine->run_frame();
  frame++;
  waitFrames = machine->main_wait ? waitFrames + 1 : 0;
  maxWaitFrames = waitFrames > maxWaitFrames ? waitFrames : maxWaitFrames;

  int32_t peak = 0;
  for (int c = 0; c < AUDIO_CHUNKS; c++) {
    int16_t out[64];
    machine->renderAudio(out, 64);
    for (int i = 0; i < 64; i++) {
      const int32_t a = out[i] < 0 ? -out[i] : out[i];
      peak = a > peak ? a : peak;
    }
  }
  return peak;
}

static void runTo(uint32_t f) {
  while (frame < f) {
    runFrame();
  }
}

// all 36 strips into screen[], also written as $TMPDIR/<name>.ppm
static void renderScreen(const char *name) {
  machine->prepare_frame();
  for (int row = 0; row < 36; row++) {
    machine->render_row(row);
    memcpy(screen[row * 8], frame_buffer, sizeof(frame_buffer));
  }
  const char *dir = getenv("TMPDIR");
  char path[512];
  snprintf(path, sizeof(path), "%s/%s.ppm", dir ? dir : "/tmp", name);
  FILE *f = fopen(path, "wb");
  TEST_ASSERT_NOT_NULL(f);
  fprintf(f, "P6\n224 288\n255\n");
  for (int y = 0; y < 288; y++) {
    for (int x = 0; x < 224; x++) {
      uint16_t v = screen[y][x];
      v = (uint16_t)((v << 8) | (v >> 8));
      const uint8_t rgb[3] = {(uint8_t)((v >> 8) & 0xf8), (uint8_t)((v >> 3) & 0xfc),
                              (uint8_t)((v << 3) & 0xf8)};
      fwrite(rgb, 1, 3, f);
    }
  }
  fclose(f);
  printf("frame %u written to %s\n", frame, path);
}

static uint32_t litPixels(int row0, int row1) {
  uint32_t lit = 0;
  for (int y = row0; y < row1; y++) {
    for (int x = 0; x < 224; x++) {
      lit += screen[y][x] != 0;
    }
  }
  return lit;
}

// the frame timing in docastle.cpp (264 lines, vsync row 28, 312 pixel
// clocks a line) is docastle's CRTC table: jjack programs the same
static void test_crtc_matches_docastle(void) {
  boot();
  runTo(60);
  printf("CRTC R0 %u R4 %u R5 %u R7 %u R9 %u\n", crtc[0], crtc[4], crtc[5], crtc[7], crtc[9]);
  TEST_ASSERT_EQUAL_UINT8(38, crtc[0]);  // 39 characters of 8 pixel clocks
  TEST_ASSERT_EQUAL_UINT8(31, crtc[4]);  // 32 rows
  TEST_ASSERT_EQUAL_UINT8(8, crtc[5]);   // + 8 lines
  TEST_ASSERT_EQUAL_UINT8(28, crtc[7]);  // vsync at row 28
  TEST_ASSERT_EQUAL_UINT8(7, crtc[9]);   // 8 lines a row
}

// attract: the handshake never stalls main, the game draws and plays sound
static void test_attract_runs(void) {
  boot();
  int32_t peak = 0;
  uint32_t spriteChanges = 0;
  uint8_t lastSprites[0x200];
  memcpy(lastSprites, memory + DOCASTLE_MEM_SPRITES, sizeof(lastSprites));
  while (frame < ATTRACT_FRAMES) {
    const int32_t p = runFrame();
    peak = p > peak ? p : peak;
    spriteChanges += memcmp(lastSprites, memory + DOCASTLE_MEM_SPRITES, sizeof(lastSprites)) != 0;
    memcpy(lastSprites, memory + DOCASTLE_MEM_SPRITES, sizeof(lastSprites));
  }

  printf("attract: sprite changes %u, max wait %u, audio peak %d\n", spriteChanges, maxWaitFrames,
         peak);
  renderScreen("jjack_attract");

  TEST_ASSERT_TRUE(machine->game_started);
  TEST_ASSERT_LESS_OR_EQUAL_UINT32(1, maxWaitFrames);
  TEST_ASSERT_GREATER_THAN_UINT32(100, spriteChanges);
  TEST_ASSERT_EQUAL_UINT32(0, litPixels(0, 24));
  TEST_ASSERT_EQUAL_UINT32(0, litPixels(264, 288));
  TEST_ASSERT_GREATER_THAN_UINT32(5000, litPixels(24, 264));
}

// coin, then start: one credit (LEDs blink), then a running game with sound
static void test_coin_and_start(void) {
  boot();
  runTo(COIN_FRAME);
  keys = BUTTON_COIN;
  runTo(COIN_FRAME + COIN_HOLD_FRAMES);
  keys = 0;
  runTo(START_FRAME);
  TEST_ASSERT_EQUAL_UINT8(1, memory[JJACK_RAM_CREDITS]);
  TEST_ASSERT_TRUE(machine->creditWaiting());

  keys = BUTTON_START;
  runTo(START_FRAME + PRESS_FRAMES);
  keys = 0;
  int32_t peak = 0;
  while (frame < GAME_FRAME) {
    const int32_t p = runFrame();
    peak = p > peak ? p : peak;
  }
  printf("game: audio peak %d\n", peak);
  renderScreen("jjack_game");
  TEST_ASSERT_EQUAL_UINT8(0, memory[JJACK_RAM_CREDITS]);
  TEST_ASSERT_FALSE(machine->creditWaiting());
  TEST_ASSERT_GREATER_THAN_INT32(0, peak);
  TEST_ASSERT_LESS_OR_EQUAL_INT32(AUDIO_MAX, peak);
}

// FIRE is BUTTON1 (BUTTONS bit 0), START is START1 (bit 3) alone: BUTTON2
// does the same as BUTTON1 and START is also EXTRA (volume)
static void test_buttons(void) {
  boot();
  keys = BUTTON_START;
  TEST_ASSERT_EQUAL_HEX8(0xf7, machine->inputPort(SEL_BUTTONS));
  keys = BUTTON_FIRE;
  TEST_ASSERT_EQUAL_HEX8(0xfe, machine->inputPort(SEL_BUTTONS));
  keys = 0;
  TEST_ASSERT_EQUAL_HEX8(0xff, machine->inputPort(SEL_BUTTONS));
  TEST_ASSERT_EQUAL_HEX8(JJACK_DSW1, machine->inputPort(SEL_DSW1));
  TEST_ASSERT_EQUAL_HEX8(JJACK_DSW2, machine->inputPort(SEL_DSW2));
}

// idle loops are skipped, not stepped: a few passes per frame, not thousands
static void test_idle_skip(void) {
  boot();
  runTo(GAME_FRAME + 120);
  printf("fetches per frame: main %u (idle %u), slave %u (idle %u)\n", fetches[MAIN_CPU] / frame,
         idleFetches[MAIN_CPU] / frame, fetches[SLAVE_CPU] / frame, idleFetches[SLAVE_CPU] / frame);
  TEST_ASSERT_NOT_EQUAL(0, machine->variant.mainIdlePc);
  TEST_ASSERT_NOT_EQUAL(0, machine->variant.mainPollPc);
  TEST_ASSERT_NOT_EQUAL(0, machine->variant.slaveIdlePc);
  TEST_ASSERT_LESS_OR_EQUAL_UINT32(4, idleFetches[MAIN_CPU] / frame);
  TEST_ASSERT_LESS_OR_EQUAL_UINT32(24, idleFetches[SLAVE_CPU] / frame);
}
#endif

int main(int argc, char **argv) {
  UNITY_BEGIN();
#ifdef HAVE_ROM
  RUN_TEST(test_crtc_matches_docastle);
  RUN_TEST(test_attract_runs);
  RUN_TEST(test_coin_and_start);
  RUN_TEST(test_idle_skip);
  RUN_TEST(test_buttons);
#endif
  return UNITY_END();
}
