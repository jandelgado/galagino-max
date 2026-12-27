#include <stddef.h>
#include <stdio.h>
#include <string.h>
#include <algorithm>
#include <unity.h>

// Asteroids Deluxe booted from its real ROMs: controls, POKEY, EAROM and
// RAMSEL wiring, picture, and hashes of attract mode and play. ROM headers
// come from romconv; without them the tests are skipped.
#if __has_include("../../src/machines/astdelux/astdelux_rom.h")
#define HAVE_ROM 1
#define GAME_ASTDELUX
#include "../../src/emulation/lzma/LzmaDec.c"
#include "../../src/emulation/arena.cpp"
#include "../../src/cpus/m6502/m6502.c"
#include "../../src/emulation/vector2d.cpp"
#include "../../src/emulation/dvg.cpp"
#include "../../src/emulation/discrete.cpp"
#include "../../src/emulation/pokey.cpp"
#include "../../src/machines/asteroids/asteroids_sound.cpp"
#define private public
#define protected public
#include "../../src/machines/dvgMachine.cpp"
#include "../../src/machines/asteroids/asteroids_board.cpp"
#include "../../src/machines/astdelux/astdelux.cpp"
#undef private
#undef protected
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
static astdelux *machine;

static uint32_t hash(uint32_t h, const void *data, size_t n) {
  const uint8_t *p = (const uint8_t *)data;
  for (size_t i = 0; i < n; i++) {
    h = (h ^ p[i]) * 16777619u;
  }
  return h;
}

// the machine's lifecycle as emulation_start() runs it
static void boot(void) {
  static bool arena = false;
  if (!arena) {
    Arena::init();
    arena = true;
  }
  delete machine;
  machine = nullptr;
  Arena::reset();  // as the menu does between games
  memset(memory, 0, sizeof(memory));
  keys = 0;
  machine = new astdelux();
  machine->init(&input, frame_buffer, sprites, memory);
  machine->reset();
  machine->start();
  machine->start();
}

static void frames(int n, unsigned int k) {
  keys = k;
  for (int i = 0; i < n; i++) {
    machine->run_frame();
  }
  keys = 0;
}

static void start_game(void) {
  boot();
  frames(400, 0);
  frames(6, BUTTON_COIN);
  frames(94, 0);
  frames(6, BUTTON_START);
  frames(200, 0);
  TEST_ASSERT_TRUE(machine->in_game());
}

static uint8_t rd(uint16_t a) { return m6502_rd(&machine->m_cpu, a); }
static void wr(uint16_t a, uint8_t v) { m6502_wr(&machine->m_cpu, a, v); }

enum : uint16_t { SHIELDS = 0x2003, COIN = 0x2400, START1 = 0x2403 };

static void test_shields_on_down(void) {
  start_game();
  for (int i = 0; i < 240; i++) {  // 4 s
    frames(1, BUTTON_DOWN);
    keys = BUTTON_DOWN;
    TEST_ASSERT_EQUAL_HEX8(0x80, rd(SHIELDS));
  }
  keys = BUTTON_B;
  TEST_ASSERT_EQUAL_HEX8(0x80, rd(SHIELDS));
}

// START resets the machine when held, so it is no action key; in game it
// must not insert a coin either
static void test_start_ignored_in_game(void) {
  start_game();
  keys = BUTTON_START | BUTTON_EXTRA | BUTTON_COIN;
  TEST_ASSERT_EQUAL_HEX8(0x7f, rd(SHIELDS));
  TEST_ASSERT_EQUAL_HEX8(0x7f, rd(COIN));
  TEST_ASSERT_EQUAL_HEX8(0x7f, rd(START1));
}

// a scoring game ends in the initials entry (either flag byte positive),
// where the shields button confirms a letter
static void test_enter_initials(void) {
  static const uint16_t ENTRY = 0x42, LETTER = 0x41;  // zero page
  start_game();
  int f = 0;
  for (; machine->in_game() && f < 20000; f++) {
    frames(1, f % 12 < 4 ? BUTTON_FIRE : f / 60 % 2 ? BUTTON_LEFT : 0);
  }
  TEST_ASSERT_FALSE(machine->in_game());
  frames(30, 0);
  TEST_ASSERT_BITS_LOW(0x80, memory[ENTRY] & memory[ENTRY + 1]);
  for (int letter = 0; letter < 3; letter++) {
    TEST_ASSERT_EQUAL(letter, memory[LETTER]);
    frames(10, letter & 1 ? BUTTON_B : BUTTON_DOWN);
    frames(10, 0);
  }
  TEST_ASSERT_BITS_HIGH(0x80, memory[ENTRY] & memory[ENTRY + 1]);
}

// the attract NMI resets the POKEY 4 times a frame; the renderer on the
// other core must never see it stopped
static void test_skctl_pulse(void) {
  boot();
  frames(60, 0);
  wr(0x2c0f, 0x00);
  TEST_ASSERT_EQUAL_HEX8(0x07, machine->soundregs[Pokey::REG_SKCTL]);
  const uint8_t held = rd(0x2c0a);  // RANDOM stands still in reset
  machine->cycles += 1000;
  TEST_ASSERT_EQUAL_HEX8(held, rd(0x2c0a));
  wr(0x2c0f, 0x07);
  machine->cycles += 1000;
  TEST_ASSERT_EQUAL_HEX8(Pokey::random(1000, false), rd(0x2c0a));
  TEST_ASSERT_EQUAL_HEX8(0xfd, rd(0x2c08));  // ALLPOT: DSW2
}

static uint8_t earom_read(uint8_t a) {
  wr(0x3200 + a, 0);
  wr(0x3a00, 0x09);
  wr(0x3a00, 0x08);
  return rd(0x2c40 + a);
}

static void earom_pulse(uint8_t a, uint8_t v, uint8_t mode) {
  wr(0x3200 + a, v);
  wr(0x3a00, mode | 1);
  wr(0x3a00, mode);
}

static void test_earom(void) {
  boot();
  TEST_ASSERT_EQUAL_HEX8(0x00, earom_read(5));  // no invalid high scores
  static const uint8_t ERASE = 0x0e, WRITE = 0x0c;
  earom_pulse(0x3f, 0, ERASE);
  TEST_ASSERT_EQUAL_HEX8(0xff, earom_read(0x3f));
  earom_pulse(0x3f, 0x5a, WRITE);
  TEST_ASSERT_EQUAL_HEX8(0x5a, earom_read(0x3f));
}

// RAMSEL is audio latch output 4 here
static void test_ramsel(void) {
  boot();
  wr(0x3c04, 0x80);
  wr(0x0210, 0x5a);
  wr(0x8310, 0xa5);
  TEST_ASSERT_EQUAL_HEX8(0x5a, memory[0x0310]);
  TEST_ASSERT_EQUAL_HEX8(0xa5, memory[0x0210]);
  TEST_ASSERT_EQUAL_HEX8(0x5a, rd(0x8210));
  wr(0x3c04, 0x7f);
  TEST_ASSERT_EQUAL_HEX8(0xa5, rd(0x0210));
  TEST_ASSERT_EQUAL_HEX8(0x5a, rd(0x8310));
}

// the program calls routines in the vector ROM at 0x4800
static void test_rom_map(void) {
  boot();
  const unsigned char *rom = machine->astdelux_rom.data(), *vrom = machine->astdelux_vrom.data();
  for (uint32_t base = 0; base < 0x10000; base += 0x8000) {
    TEST_ASSERT_EQUAL_HEX8(vrom[0], rd(base + 0x4800));
    TEST_ASSERT_EQUAL_HEX8(vrom[0x3a2], rd(base + 0x4ba2));
    TEST_ASSERT_EQUAL_HEX8(vrom[0xfff], rd(base + 0x57ff));
    TEST_ASSERT_EQUAL_HEX8(rom[0], rd(base + 0x6000));
    TEST_ASSERT_EQUAL_HEX8(rom[0x1fff], rd(base + 0x7fff));
  }
}

// MAME astdelux.lay: grey x (0.533, 1, 1)
static void test_overlay_tint(void) {
  boot();
  for (int i = 1; i < 16; i++) {
    const uint16_t c = __builtin_bswap16(machine->strip_palette(0)[i]);
    const int level = 80 + i * 11, r = (c >> 11) << 3, g = ((c >> 5) & 0x3f) << 2, b = (c & 0x1f) << 3;
    TEST_ASSERT_INT_WITHIN(8, level * 8 / 15, r);
    TEST_ASSERT_INT_WITHIN(8, level, g);
    TEST_ASSERT_INT_WITHIN(8, level, b);
  }
  TEST_ASSERT_EQUAL_HEX16(0, machine->strip_palette(0)[0]);
}

// x range and height of the display list from VRAM word `from` up to the
// text line's end: its next LABS, HALT or RTS after the first glyph
static void line_size(uint16_t from, uint16_t labs, int &x0, int &x1, int &height) {
  static uint8_t list[dvgMachine::VRAM_SIZE];
  static vec2d::Line l[dvgMachine::MAX_LINES];
  memset(list, 0, sizeof(list));
  memcpy(list, memory + dvgMachine::VRAM_OFS + from * 2, sizeof(list) - from * 2);
  uint16_t w = 0;
  for (uint16_t seen = 0;; w++) {
    const uint8_t op = list[w * 2 + 1] >> 4;
    seen += op == 0xa;
    if (seen > labs || op == 0xb || op == 0xd) {
      break;
    }
  }
  list[w * 2 + 1] = 0xb0;  // HALT
  dvg::Memory m = machine->dvg_mem;
  m.ram = list;
  const uint16_t count = dvg::decode(m, l, dvgMachine::MAX_LINES);
  TEST_ASSERT_GREATER_THAN(40, count);
  int y0 = 1023, y1 = 0;
  x0 = 1023;
  x1 = 0;
  for (uint16_t i = 0; i < count; i++) {
    x0 = std::min<int>(x0, std::min<int>(l[i].x0, l[i].x1));
    x1 = std::max<int>(x1, std::max<int>(l[i].x0, l[i].x1));
    y0 = std::min<int>(y0, std::min<int>(l[i].y0, l[i].y1));
    y1 = std::max<int>(y1, std::max<int>(l[i].y0, l[i].y1));
  }
  height = y1 - y0;
}

// "(C)(P)1980 ATARI INC" doubled and centered, 196 x 12 units in the ROM
static void test_copyright(void) {
  int x0, x1, height;
  boot();
  frames(500, 0);
  uint16_t w = 0;
  const uint8_t *vram = memory + dvgMachine::VRAM_OFS;
  while (vram[w * 2] != 0xc5 || vram[w * 2 + 1] != 0xc9) {  // JSRL marks
    TEST_ASSERT_LESS_THAN(dvgMachine::VRAM_SIZE / 2 - 1, ++w);
  }
  line_size(w - 2, 1, x0, x1, height);  // LABS before it
  TEST_ASSERT_INT_WITHIN(4, 392, x1 - x0);
  TEST_ASSERT_INT_WITHIN(4, 546, (x0 + x1) / 2);
  TEST_ASSERT_INT_WITHIN(4, 24, height);

  start_game();
  line_size(0x381, 1, x0, x1, height);  // marks at 0x381, then the text's LABS
  TEST_ASSERT_INT_WITHIN(4, 392, x1 - x0);
  TEST_ASSERT_INT_WITHIN(4, 512, (x0 + x1) / 2);
  TEST_ASSERT_INT_WITHIN(4, 24, height);
}

// loudest POKEY setting of the game (two voices, volumes 4 and 8) alone,
// then with a full explosion and thrust
static void test_audio_range(void) {
  boot();
  frames(60, 0);  // the game starts the POKEY
  TEST_ASSERT_EQUAL_HEX8(0x07, machine->soundregs[Pokey::REG_SKCTL]);
  static const uint8_t regs[8] = {15, 0xa4, 0, 0, 0, 0, 48, 0xa8};
  for (int i = 0; i < 8; i++) {
    wr(0x2c00 + i, regs[i]);
  }
  int16_t onset[AUDIO_CHUNK];
  for (int c = 0; c < 40; c++) {  // 0.1 s: the step at the start clips
    machine->renderAudio(onset, AUDIO_CHUNK);
  }
  int peak[2] = {};
  for (int loud = 0; loud < 2; loud++) {
    int16_t out[AUDIO_CHUNK];
    for (int c = 0; c < 400; c++) {
      machine->renderAudio(out, AUDIO_CHUNK);
      for (int i = 0; i < AUDIO_CHUNK; i++) {
        peak[loud] = abs(out[i]) > peak[loud] ? abs(out[i]) : peak[loud];
      }
    }
    wr(0x3600, 0xbc);
    wr(0x3c03, 0x80);
  }
  TEST_ASSERT_GREATER_THAN(250, peak[0]);
  TEST_ASSERT_LESS_THAN(AUDIO_MAX, peak[0]);
  TEST_ASSERT_GREATER_THAN(peak[0], peak[1]);
  TEST_ASSERT_LESS_OR_EQUAL(AUDIO_MAX, peak[1]);
}

// CPU, RAM, registers, audio and picture after `n` frames
static uint32_t run(int n, bool play, uint16_t &lines, uint32_t &in_game) {
  boot();
  uint32_t seed = 3, h = 2166136261u;
  lines = 0;
  in_game = 0;
  for (int f = 0; f < n; f++) {
    keys = 0;
    if (play) {
      seed = seed * 1664525u + 1013904223u;
      static const unsigned int moves[4] = {BUTTON_LEFT, BUTTON_RIGHT, BUTTON_UP, BUTTON_DOWN};
      keys = f % 2400 >= 400 && f % 2400 < 406 ? BUTTON_COIN : 0;
      keys |= f % 2400 >= 500 && f % 2400 < 506 ? BUTTON_START : 0;
      keys |= f % 2400 > 600 ? moves[(seed >> 20) & 3] : 0;
      keys |= f % 2400 > 600 && ((seed >> 24) & 3) == 0 ? BUTTON_FIRE : 0;
    }
    machine->run_frame();
    in_game += f > 60 && machine->in_game();  // after the power on RAM test
    lines = machine->go_list->data.count > lines ? machine->go_list->data.count : lines;
    if (f % 100 == 0) {
      machine->prepare_frame();
      for (int row = 0; row < 36; row++) {
        memset(frame_buffer, 0, sizeof(frame_buffer));
        machine->render_row(row);
        h = hash(h, frame_buffer, sizeof(frame_buffer));
      }
      int16_t out[AUDIO_CHUNK];
      machine->renderAudio(out, AUDIO_CHUNK);
      h = hash(h, out, sizeof(out));
    }
  }
  h = hash(h, &machine->m_cpu, offsetof(m6502_t, read));
  h = hash(h, memory, sizeof(memory));
  h = hash(h, machine->soundregs, sizeof(machine->soundregs));
  h = hash(h, &machine->cycles, sizeof(machine->cycles));
  printf("astdelux %d frames%s: hash 0x%08x, %u in game, %u lines\n", n, play ? " play" : "", h, in_game, lines);
  return h;
}

static void test_play(void) {
  uint16_t lines;
  uint32_t in_game;
  const uint32_t attract = run(6000, false, lines, in_game);
  TEST_ASSERT_EQUAL(0, in_game);
  TEST_ASSERT_TRUE(machine->game_started);
  const uint32_t play = run(12000, true, lines, in_game);
  TEST_ASSERT_GREATER_THAN(5000, in_game);
  TEST_ASSERT_LESS_THAN(dvgMachine::MAX_LINES, lines);
  TEST_ASSERT_EQUAL_HEX32(0xf26c2a3a, attract);
  TEST_ASSERT_EQUAL_HEX32(0x929c77e4, play);
}
#endif

int main(int, char **) {
  UNITY_BEGIN();
#ifdef HAVE_ROM
  RUN_TEST(test_shields_on_down);
  RUN_TEST(test_start_ignored_in_game);
  RUN_TEST(test_enter_initials);
  RUN_TEST(test_skctl_pulse);
  RUN_TEST(test_earom);
  RUN_TEST(test_ramsel);
  RUN_TEST(test_rom_map);
  RUN_TEST(test_overlay_tint);
  RUN_TEST(test_copyright);
  RUN_TEST(test_audio_range);
  RUN_TEST(test_play);
#endif
  return UNITY_END();
}
