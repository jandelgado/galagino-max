#include <stdio.h>
#include <string.h>
#include <unity.h>

// Pac-Man with its RAM and ROM served by the shared memory map (mappedZ80):
// the game must do exactly what it did with its own address compare chain.
// RAM and CPU hash to the values recorded with the old handlers, in attract
// and with a coin, a start and stick input. ROM headers come from romconv;
// without them the tests are skipped.
#if __has_include("../../src/machines/pacman/pacman_rom.h")
#define HAVE_ROM 1
#define ENABLE_PACMAN
#if __has_include("../../src/machines/mspacman/mspacman_rom.h") && \
    __has_include("../../src/machines/theglob/theglob_rom.h") && \
    __has_include("../../src/machines/pengo/pengo_rom.h") && \
    __has_include("../../src/machines/alibaba/alibaba_rom.h") && \
    __has_include("../../src/machines/crush/crush_rom.h") && \
    __has_include("../../src/machines/eyes/eyes_rom.h") && \
    __has_include("../../src/machines/lizwiz/lizwiz_rom.h") && \
    __has_include("../../src/machines/mrtnt/mrtnt_rom.h")
#define HAVE_FAMILY 1
#define ENABLE_MSPACMAN
#define ENABLE_THEGLOB
#define ENABLE_PENGO
#define ENABLE_ALIBABA
#define ENABLE_CRUSH
#define ENABLE_EYES
#define ENABLE_LIZWIZ
#define ENABLE_MRTNT
#endif
#include "../../src/emulation/lzma/LzmaDec.c"
#include "../../src/emulation/arena.cpp"
#include "../../src/emulation/blit.cpp"
#include "../../src/cpus/z80/Z80.c"
#include "../../src/machines/tileaddr.cpp"
#include "../../src/emulation/namco_wsg.cpp"
#define private public
#define protected public
#ifndef PACMAN_REFERENCE  // reference run: pacman.cpp before the map
#include "../../src/machines/mappedZ80.cpp"
#endif
#include "../../src/machines/pacman/pacman.cpp"
#ifdef HAVE_FAMILY
#include "../../src/machines/mspacman/mspacman.cpp"
#include "../../src/machines/theglob/theglob.cpp"
#include "../../src/machines/pengo/pengo.cpp"
#include "../../src/machines/alibaba/alibaba.cpp"
#include "../../src/machines/crush/crush.cpp"
#include "../../src/machines/eyes/eyes.cpp"
#include "../../src/machines/lizwiz/lizwiz.cpp"
#include "../../src/machines/mrtnt/mrtnt.cpp"
#endif
#undef private
#undef protected
#endif

void setUp(void) {}
void tearDown(void) {}

#ifdef HAVE_ROM
static Input input;
static unsigned short frame_buffer[224 * 8];
static sprite_S sprites[128];
static unsigned char memory[RAMSIZE];
static machineBase *machine;
static unsigned int keys;

unsigned int Input::buttons_get(void) { return keys; }
bool Input::demoSoundsOff(void) { return false; }

// accesses since the last clear: all, served by the map, into 0xa000-0xbfff
static uint32_t accesses, mapped, aboveRom;
static const Z80Map *activeMap(void) { return static_cast<mappedZ80 *>(machine)->z80Map; }
static void tally(const uint8_t *page, unsigned short a) {
  accesses++;
  mapped += page != nullptr;
  aboveRom += a >= 0xa000 && a < 0xc000;
}

extern "C" {
unsigned char OpZ80_INL(unsigned short a) {
  tally(activeMap()->fetchPage(a), a);
  return machine->opZ80(a);
}
unsigned char OpPrefixZ80_INL(unsigned short a) {
  tally(activeMap()->readPage(a), a);
  return machine->opPrefixZ80(a);
}
unsigned char RdZ80(unsigned short a) {
  tally(activeMap()->readPage(a), a);
  return machine->rdZ80(a);
}
void WrZ80(unsigned short a, unsigned char v) {
  tally(activeMap()->writePage(a), a);
  machine->wrZ80(a, v);
}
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
template <class M> static void boot(void) {
  static bool arena = false;
  if (!arena) {
    Arena::init();
    arena = true;
  }
  delete machine;
  Arena::reset();  // as the menu does between games
  machine = new M();
  machine->init(&input, frame_buffer, sprites, memory);
  machine->reset();
  machine->start();
  machine->start();
}

static const uint32_t PACMAN_RAM = 0x1100;   // 0x4000-0x4fff, sprite RAM 2 at 0x5060
static const uint32_t ALIBABA_RAM = 0x1400;  // and its RAM at 0x9000-0x93ff

// RAM, sound registers and CPU after `frames` frames
template <class M> static uint32_t run(int frames, bool play, uint32_t ram) {
  boot<M>();
  uint32_t seed = 3;
  for (int f = 0; f < frames; f++) {
    keys = 0;
    if (play) {
      seed = seed * 1664525u + 1013904223u;
      static const unsigned int dirs[4] = {BUTTON_UP, BUTTON_DOWN, BUTTON_LEFT, BUTTON_RIGHT};
      keys = f % 2400 >= 400 && f % 2400 < 410 ? BUTTON_COIN : 0;
      keys |= f % 2400 >= 500 && f % 2400 < 510 ? BUTTON_START : 0;
      keys |= f % 2400 > 600 ? dirs[(seed >> 20) & 3] : 0;
    }
    machine->run_frame();
  }
  keys = 0;

  const Z80 &z = machine->cpu[0];  // the family has one CPU
  uint32_t h = hash(2166136261u, &z, offsetof(Z80, R) + 1);
  h = hash(h, memory, ram);
  return hash(h, machine->soundregs, sizeof(machine->soundregs));
}

template <class M>
static void check(const char *name, int frames, bool play, uint32_t expect, uint32_t ram = PACMAN_RAM) {
  const uint32_t h = run<M>(frames, play, ram);
  printf("%s %d frames%s: hash 0x%08x, started %d\n", name, frames, play ? " play" : "", h,
         machine->game_started);
#ifndef PACMAN_REFERENCE  // the reference run only prints
  TEST_ASSERT_EQUAL_HEX32(expect, h);
  TEST_ASSERT_TRUE(machine->game_started);
#endif
}

static void test_pacman(void) {
  check<pacman>("pacman", 600, false, 0x98a72663);
  check<pacman>("pacman", 6000, false, 0x7d90a406);
  check<pacman>("pacman", 3000, true, 0x8c1a70dd);
  check<pacman>("pacman", 12000, true, 0xbc9b817a);
}

// The subclasses, each with its own ROM layout, traps or decryption. The
// hashes were recorded while they still had their own handlers.
#ifdef HAVE_FAMILY
static void runFrames(int frames, unsigned int held) {
  keys = held;
  for (int f = 0; f < frames; f++) {
    machine->run_frame();
  }
  keys = 0;
}

// Pac-Man program RAM 0x4e00: 1 attract, 2 credit inserted, 3 game running
static const uint16_t GAME_MODE = 0x0e00;
static const uint8_t MODE_PLAYING = 3;

static void test_mspacman_starts_a_game(void) {
  boot<mspacman>();
  runFrames(600, 0);
  runFrames(10, BUTTON_COIN);
  runFrames(60, 0);
  runFrames(10, BUTTON_START);
  runFrames(300, 0);
  TEST_ASSERT_EQUAL_UINT8(MODE_PLAYING, memory[GAME_MODE]);
}

// the bootleg has no decode latch: every former trap address is plain ROM
static void test_mspacman_rom_is_plain(void) {
  accesses = mapped = aboveRom = 0;
  run<mspacman>(12000, true, PACMAN_RAM);
  printf("mspacman mapped %u per mille, aboveRom %u\n", (unsigned)(1000ull * mapped / accesses),
         (unsigned)aboveRom);
  TEST_ASSERT_EQUAL_UINT32(0, aboveRom);
  TEST_ASSERT_GREATER_THAN_UINT32(990, (uint32_t)(1000ull * mapped / accesses));  // per mille

  static const uint16_t FORMER_TRAPS[] = {0x0038, 0x03b0, 0x1600, 0x2120, 0x3ff0, 0x3ff8, 0x8000, 0x97f0};
  for (uint16_t a : FORMER_TRAPS) {
    TEST_ASSERT_NOT_NULL(activeMap()->readPage(a));
  }
}

static void test_mspacman_boots_the_same_twice(void) {
  const uint32_t first = run<mspacman>(3000, true, PACMAN_RAM);
  TEST_ASSERT_EQUAL_HEX32(first, run<mspacman>(3000, true, PACMAN_RAM));
}

// The one program byte the game runs that differs between the two bootleg
// sets: CP (HL) in mspacmab, where Ms. Pac-Man pauses a frame per dot; the
// dump in mspacmbe skips that and the speed patterns (speed-up hack).
static const uint16_t SPEED_BYTE = 0x180b;
static const uint8_t NORMAL_SPEED = 0xbe;

// Hashes of the set romconv built from (mspacmab.zip, else mspacmbe.zip);
// not comparable with the original set's
static void test_mspacman(void) {
  boot<mspacman>();
  const bool normal = activeMap()->readPage(SPEED_BYTE)[Z80Map::offset(SPEED_BYTE)] == NORMAL_SPEED;
  printf("mspacman set: %s\n", normal ? "mspacmab" : "mspacmbe");
  check<mspacman>("mspacman", 6000, false, normal ? 0x965b9204 : 0x662f2f9e);
  check<mspacman>("mspacman", 12000, true, normal ? 0x5bf97b6d : 0xb318f137);
}

static void test_theglob(void) {
  check<theglob>("theglob", 6000, false, 0x3f63bd69);
  check<theglob>("theglob", 12000, true, 0x566a1e4f);
}

static void test_pengo(void) {
  check<pengo>("pengo", 6000, false, 0xc32dec34);
  check<pengo>("pengo", 12000, true, 0xa068a7eb);
}

static void test_alibaba(void) {
  check<alibaba>("alibaba", 6000, false, 0x2cd4de44, ALIBABA_RAM);
  check<alibaba>("alibaba", 12000, true, 0xbb47f539, ALIBABA_RAM);
}

static void test_crush(void) {
  check<crush>("crush", 6000, false, 0xc51ad5ab);
  check<crush>("crush", 12000, true, 0xc89b7d1e);
}

static void test_eyes(void) {
  check<eyes>("eyes", 6000, false, 0x0829711c);
  check<eyes>("eyes", 12000, true, 0xaffa13bd);
}

static void test_lizwiz(void) {
  check<lizwiz>("lizwiz", 6000, false, 0xc2eb0836);
  check<lizwiz>("lizwiz", 12000, true, 0x247ec50f);
}

static void test_mrtnt(void) {
  check<mrtnt>("mrtnt", 6000, false, 0x98cdc6c7);
  check<mrtnt>("mrtnt", 12000, true, 0x256a6476);
}
#endif

#include "../frame_trace.h"

#ifdef HAVE_FAMILY
// Pengo's attract and play show only flip x, no sprite off the left edge,
// bank 0 of graphics, palette and color table, sprite color bit 5 clear and
// no sprite near native x 0 (the wraparound copy). This run forces every
// flip combination on slots 1-6, slot 1 partly off the left edge, slot 2
// partly off the right edge, slot 3 at native x 257-271 (its wrapped copy
// in panel rows 2-3; varying code), color bit 5 on slots 1 and 2, every bank
// combination and the flip screen. From hashed frame 20 (frame 524, in
// play) on.
static void forcePengo(machineBase *m, int n) {
  if (n < 20) {
    return;
  }
  pengo *p = static_cast<pengo *>(m);
  for (int i = 0; i < 6; i++) {
    uint8_t &attr = memory[0x0ff2 + 2 * i];
    attr = (uint8_t)((attr & ~3) | ((i + n) & 3));
  }
  p->sprite_coords[2] = (uint8_t)(241 + n % 7);  // slot 1: x -7..-1
  p->sprite_coords[4] = (uint8_t)(17 + n % 15);  // slot 2: x 209..223
  p->sprite_coords[6] = (uint8_t)(100 + n % 64); // slot 3: x 139..76
  p->sprite_coords[7] = (uint8_t)(1 + n % 15);   // slot 3: x_hw 1..15
  memory[0x0ff6] = (uint8_t)((memory[0x0ff6] & 3) | ((n % 64) << 2));
  if ((n >> 4) & 1) {
    memory[0x0ff3] |= 0x20;
    memory[0x0ff5] |= 0x20;
  }
  p->gfx_bank = n & 1;
  p->palette_bank = (n >> 1) & 1;
  p->colortable_bank = (n >> 2) & 1;
  p->flipscreen = (n >> 3) & 1;
}
#endif

// MAME pacman_state::draw_sprites: native y = posram[0] - 31, sprites 0-2
// one more (m_xoffsethack, Pac-Man boards except Pengo). ROT90 over 224
// lines puts a sprite's left column at 239 - posram[0], sprites 0-2 at 238.
// Measured against MAME snapshots (pacman, mspacman: sprites 1-2 match only
// 1 px left of the others). pos: posram's offset in memory.
static void checkSpriteX(uint16_t pos) {
  for (int n = 0; n < 8; n++) {
    for (int k = 0; k < 8; k++) {
      memory[pos + 2 * k] = 0;  // column 239: off screen
    }
    memory[pos + 2 * n] = 100;
    memory[pos + 2 * n + 1] = 100;
    machine->prepare_frame();
    TEST_ASSERT_EQUAL_INT(1, machine->active_sprites);
    TEST_ASSERT_EQUAL_INT(139 - (n < 3), machine->sprite[0].x);
  }
}

static void test_sprite_x(void) {
  boot<pacman>();
  checkSpriteX(0x1060);
#ifdef HAVE_FAMILY
  boot<alibaba>();
  checkSpriteX(0x1050);
#endif
}

static unsigned short screen[288][224];

// one hardware sprite (3) with code `code` at posram = pos0, pos1 over a
// blank playfield, all other sprites off screen
static void renderSprite(uint8_t code, uint8_t pos0, uint8_t pos1) {
  memset(memory, 0x40, 0x400);  // space tile
  memset(memory + 0x400, 0, 0x400);
  for (int k = 0; k < 8; k++) {
    memory[0x1060 + 2 * k] = 0;  // column 239: off screen
  }
  memory[0x0ff0 + 6] = code << 2;
  memory[0x0ff1 + 6] = 1;
  memory[0x1060 + 6] = pos0;
  memory[0x1061 + 6] = pos1;
  machine->prepare_frame();
  for (int row = 0; row < 36; row++) {
    memset(frame_buffer, 0, sizeof(frame_buffer));
    machine->render_row(row);
    memcpy(screen[8 * row], frame_buffer, sizeof(frame_buffer));
  }
}

// MAME pacman_state::draw_sprites clips the sprites to native x 16-271 =
// panel lines 16-271 and draws each one again 256 native x further left
// (sx - 256): a sprite at line 262 shows its rows 10-15 at lines 16-21.
// MAME draws the pacman tilemap opaque (TILEMAP_DRAW_OPAQUE). lizwiz has
// colors whose pen 0 is not black (19 and up): blank tiles show it.
static void test_tile_pen0(void) {
  boot<lizwiz>();
  static const int ROW = 10, COLOR = 19;
  const unsigned short addr = tileaddr[ROW][0];
  int code = 0;
  for (; code < 256; code++) {
    memory[addr] = code;
    const unsigned short *t = static_cast<lizwiz *>(machine)->tileRom(addr);
    bool blank = true;
    for (int i = 0; i < 8; i++) {
      blank = blank && t[i] == 0;
    }
    if (blank) {
      break;
    }
  }
  TEST_ASSERT_LESS_THAN_INT(256, code);

  for (int col = 0; col < 28; col++) {
    memory[tileaddr[ROW][col]] = code;
    memory[0x400 + tileaddr[ROW][col]] = COLOR;
  }
  const unsigned short pen0 = static_cast<lizwiz *>(machine)->colorRom(COLOR)[0];
  TEST_ASSERT_NOT_EQUAL(0, pen0);
  memset(frame_buffer, 0, sizeof(frame_buffer));
  machine->render_row(ROW);
  for (int i = 0; i < 224 * 8; i++) {
    TEST_ASSERT_EQUAL_HEX16(pen0, frame_buffer[i]);
  }
}

// pengo sprites as MAME draws them: slot 1 under slot 0 at the same place,
// colors `under` and `over` (color table bank 1: colors 32-63), code `code`;
// over NO_SPRITE: slot 0 off screen
static const uint8_t NO_SPRITE = 0xff;
static void renderPengo(uint8_t code, uint8_t under, uint8_t over) {
  pengo *p = static_cast<pengo *>(machine);
  p->colortable_bank = 1;
  memset(memory, 0, 0x800);
  memset(p->sprite_coords, 0, sizeof(p->sprite_coords));  // column 239: off screen
  for (int slot = over == NO_SPRITE ? 1 : 0; slot < 2; slot++) {
    memory[SPRITERAM_BASE + 2 * slot] = code << 2;
    memory[SPRITERAM_BASE + 2 * slot + 1] = slot ? under : over;
    p->sprite_coords[2 * slot] = 120;
    p->sprite_coords[2 * slot + 1] = 150;
  }
  machine->prepare_frame();
  for (int row = 0; row < 36; row++) {
    memset(frame_buffer, 0, sizeof(frame_buffer));
    machine->render_row(row);
    memcpy(screen[8 * row], frame_buffer, sizeof(frame_buffer));
  }
}

// MAME transmask: a pengo sprite pen is transparent where its color table
// entry is 0 (black), not only pen 0. Color 54 has pens 0 and 2 black,
// color 51 only pen 0. Black pens of the top sprite must not cover the
// one below.
static void test_pengo_sprite_black(void) {
  boot<pengo>();
  static unsigned short below[288][224];
  int covered = 0, shown = 0;
  for (int code = 0; code < 64; code++) {
    renderPengo(code, 51 & 0x1f, NO_SPRITE);
    memcpy(below, screen, sizeof(below));
    renderPengo(code, 51 & 0x1f, 54 & 0x1f);
    for (int y = 0; y < 288; y++) {
      for (int x = 0; x < 224; x++) {
        covered += screen[y][x] == 0 && below[y][x] != 0;
        shown += screen[y][x] != below[y][x];
      }
    }
  }
  TEST_ASSERT_GREATER_THAN_INT(0, shown);
  TEST_ASSERT_EQUAL_INT(0, covered);
}

static void test_sprite_wrap(void) {
  boot<pacman>();
  static unsigned short base[288][224], whole[288][224];
  renderSprite(0, 0, 100);  // column 239: off screen
  memcpy(base, screen, sizeof(base));
  // the first code with pixels in rows 0-9 and in rows 10-15
  int code = 0;
  for (; code < 64; code++) {
    renderSprite(code, 100, 172);  // line 100
    bool top = false, bottom = false;
    for (int r = 0; r < 16; r++) {
      for (int x = 0; x < 224; x++) {
        if (screen[100 + r][x] != base[100 + r][x]) {
          (r < 10 ? top : bottom) = true;
        }
      }
    }
    if (top && bottom) {
      break;
    }
  }
  TEST_ASSERT_LESS_THAN_INT(64, code);
  memcpy(whole, screen, sizeof(whole));

  renderSprite(code, 100, 10);  // line 262
  for (int y = 0; y < 288; y++) {
    int r = -1;  // sprite row shown on line y
    if (y >= 262 && y < 272) {
      r = y - 262;
    } else if (y >= 16 && y < 22) {
      r = y - 6;
    }
    for (int x = 0; x < 224; x++) {
      const bool drawn = screen[y][x] != base[y][x];
      const bool expect = r >= 0 && whole[100 + r][x] != base[100 + r][x];
      char msg[32];
      snprintf(msg, sizeof(msg), "line %d x %d", y, x);
      TEST_ASSERT_EQUAL_MESSAGE(expect, drawn, msg);
    }
  }
}

// rendered frames, recorded before the shared blit code, re-recorded
// (except pengo) with the sprites 0-2 x fix, lizwiz again with the
// sprite clip and wraparound
static void test_frames(void) {
  boot<pacman>();
  checkFrames("pacman", machine, frame_buffer, keys, 0x8ef66093);
#ifdef HAVE_FAMILY
  boot<mspacman>();
  // the speed-up set mspacmbe plays differently: only mspacmab recorded
  if (activeMap()->readPage(SPEED_BYTE)[Z80Map::offset(SPEED_BYTE)] == NORMAL_SPEED) {
    checkFrames("mspacman", machine, frame_buffer, keys, 0x01ccb380);
  }
  boot<theglob>();
  checkFrames("theglob", machine, frame_buffer, keys, 0x1057b696);
  // pengo: 0x6f298206 before the MAME sprite fixes; forced 0x96c12365 on
  // the old render code and after the blit conversion (see the commit of
  // this run's color bit 5 and wraparound forcing for each fix's hash)
  boot<pengo>();
  checkFrames("pengo", machine, frame_buffer, keys, 0xa9ba1d5c);
  boot<pengo>();
  checkFrames("pengo forced", machine, frame_buffer, keys, 0xa6d03fcf, forcePengo);
  boot<alibaba>();
  checkFrames("alibaba", machine, frame_buffer, keys, 0xc365abe8);
  boot<crush>();
  checkFrames("crush", machine, frame_buffer, keys, 0xd33f9ee9);
  boot<eyes>();
  checkFrames("eyes", machine, frame_buffer, keys, 0x1fdcfe9f);
  boot<lizwiz>();
  checkFrames("lizwiz", machine, frame_buffer, keys, 0x138d9d99);
  boot<mrtnt>();
  checkFrames("mrtnt", machine, frame_buffer, keys, 0xe7c07698);
#endif
}

#ifdef LED_PIN
#include "../led_trace.h"

// LED colors per frame and menu colors, recorded before the LED helpers
static void test_leds(void) {
  boot<pacman>();
  checkLeds("pacman", machine, keys, pacman::MENU_LEDS, 0xd406f5fd, 0x629cf4ad);
#ifdef HAVE_FAMILY
  boot<theglob>();
  checkLeds("theglob", machine, keys, theglob::MENU_LEDS, 0x56300a81, 0xf5980436);
  boot<crush>();
  checkLeds("crush", machine, keys, crush::MENU_LEDS, 0x763f6322, 0xfb3e5544);
  boot<eyes>();
  checkLeds("eyes", machine, keys, eyes::MENU_LEDS, 0x3f99a17b, 0xada0726b);
  boot<lizwiz>();
  checkLeds("lizwiz", machine, keys, lizwiz::MENU_LEDS, 0x205f54d5, 0xfd477ba2);
  boot<mrtnt>();
  checkLeds("mrtnt", machine, keys, mrtnt::MENU_LEDS, 0x39c7e92f, 0x11b08213);
#endif
}
#endif
#endif

int main(int, char **) {
  UNITY_BEGIN();
#ifdef HAVE_ROM
  RUN_TEST(test_pacman);
#ifdef HAVE_FAMILY
  RUN_TEST(test_mspacman_starts_a_game);
  RUN_TEST(test_mspacman_rom_is_plain);
  RUN_TEST(test_mspacman_boots_the_same_twice);
  RUN_TEST(test_mspacman);
  RUN_TEST(test_theglob);
  RUN_TEST(test_pengo);
  RUN_TEST(test_alibaba);
  RUN_TEST(test_crush);
  RUN_TEST(test_eyes);
  RUN_TEST(test_lizwiz);
  RUN_TEST(test_mrtnt);
#endif
  RUN_TEST(test_frames);
  RUN_TEST(test_sprite_x);
  RUN_TEST(test_sprite_wrap);
  RUN_TEST(test_tile_pen0);
  RUN_TEST(test_pengo_sprite_black);
#ifdef LED_PIN
  RUN_TEST(test_leds);
#endif
#endif
  return UNITY_END();
}
