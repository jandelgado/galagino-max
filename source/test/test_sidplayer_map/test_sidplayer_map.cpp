#include <stddef.h>
#include <stdio.h>
#include <string.h>
#include <unity.h>

// SidPlayer with the tune RAM window (and its alias) served by the 6502
// memory map: every game's tune must play exactly as with the old compare
// chain. Tune RAM, zero page + stack, CPU registers, stray count and every
// output sample hash to the values recorded with the old handlers, for all
// songs of each tune, plus the effect entries the games JSR into. SID
// headers come from romconv; without them the tests are skipped.
#if __has_include("../../src/machines/bublbobl/bublbobl_sid.h") && \
    __has_include("../../src/machines/commando/commando_sid.h") && \
    __has_include("../../src/machines/cbdash/cbdash_sid.h") && \
    __has_include("../../src/machines/gng/gng_sid.h") && \
    __has_include("../../src/machines/contra/contra_sid.h") && \
    __has_include("../../src/machines/marble/marble_rom.h")
#define HAVE_ROM 1
#include "../../src/emulation/lzma/LzmaDec.c"
#include "../../src/emulation/arena.cpp"
#include "../../src/cpus/m6502/m6502.c"
#include "../../src/emulation/sid.cpp"
#define private public
#include "../../src/emulation/sidplayer.cpp"
#undef private
#include "../../src/machines/bublbobl/bublbobl_sid.h"
#include "../../src/machines/commando/commando_sid.h"
#include "../../src/machines/cbdash/cbdash_sid.h"
#include "../../src/machines/gng/gng_sid.h"
#include "../../src/machines/contra/contra_sid.h"
#include "../../src/machines/marble/marble_rom.h"
#endif

void setUp(void) {}
void tearDown(void) {}

#ifdef HAVE_ROM
static const uint16_t MAX_RAM = 0x4000;
static uint8_t tune_ram[MAX_RAM];
static SidPlayer player;
static PsidInfo info;
static int16_t buf[400];  // one 60 Hz frame at 24 kHz

// how each game loads its tune (<game>.cpp / .h)
struct Tune {
  const char *name;
  const uint8_t *file;
  uint32_t len;
  uint16_t ram_size;  // 0: payload length (cbdash)
  uint16_t alias_from, alias_to, alias_size;
  uint16_t fx_entry;  // JSR effect entry, 0: none
  uint8_t fx_count;
};

// the PSID file in file_buf, whatever block the game's Arena plan picks
static uint8_t file_buf[0x4000];
static const uint8_t *file(const FlashAsset<unsigned char, COMPRESSED> &blob, uint32_t *len) {
  const Asset<unsigned char, COMPRESSED> a(blob);
  TEST_ASSERT_TRUE(a.size() <= sizeof(file_buf));
  a.decodeInto(file_buf);
  *len = a.size();
  return file_buf;
}
static const uint8_t *file(const FlashAsset<unsigned char, PLAIN> &blob, uint32_t *len) {
  *len = blob.count;
  return blob.data;
}

static uint32_t hash(uint32_t h, const void *data, size_t n) {
  const uint8_t *p = (const uint8_t *)data;
  for (size_t i = 0; i < n; i++) {
    h = (h ^ p[i]) * 16777619u;
  }
  return h;
}

// every song `frames` frames; play: effects JSRed in while a song runs
static uint32_t run(const Tune &t, int frames, bool play) {
  TEST_ASSERT_TRUE(psidParse(t.file, t.len, &info));
  const uint16_t ram_size = t.ram_size ? t.ram_size : info.payload_len;
  TEST_ASSERT_TRUE(ram_size <= MAX_RAM);
  TEST_ASSERT_TRUE(player.load(info, tune_ram, ram_size));
  if (t.alias_size) {
    player.alias(t.alias_from, t.alias_to, t.alias_size);
  }

  uint32_t h = 2166136261u;
  for (uint8_t song = 1; song <= info.songs; song++) {
    player.start(song);
    for (int f = 0; f < frames; f++) {
      if (play && t.fx_entry && f % 90 == 45) {
        player.jsr(t.fx_entry, (uint8_t)((f / 90) % t.fx_count));
      }
      player.render(buf, 400);
      h = hash(h, buf, sizeof(buf));
    }

    // registers up to the hooks: pc, a, x, y, sp, p
    h = hash(h, &player.cpu, offsetof(m6502_t, read));
    h = hash(h, &player.cpu.irq, 2);
    h = hash(h, tune_ram, ram_size);
    h = hash(h, player.low, sizeof(player.low));
    const uint32_t state[] = {player.stray_count, player.samples_to_play, player.playing};
    h = hash(h, state, sizeof(state));
  }
  return h;
}

static void check(const Tune &t, int frames, bool play, uint32_t expect) {
  const uint32_t h = run(t, frames, play);
  printf("%s %d frames per song%s: hash 0x%08x\n", t.name, frames, play ? " fx" : "", h);
  TEST_ASSERT_EQUAL_HEX32(expect, h);
}

static void test_bublbobl(void) {
  uint32_t len;
  const uint8_t *f = file(bublbobl_sid_blob, &len);
  const Tune t = {"bublbobl", f, len, 0x10000 - 0xea40, 0, 0, 0, 0, 0};
  check(t, 600, false, 0x4b1eeb8f);
}

static void test_commando(void) {
  uint32_t len;
  const uint8_t *f = file(commando_sid_blob, &len);
  const Tune t = {"commando", f, len, 0x1000, 0, 0, 0, 0x500f, 4};
  check(t, 600, false, 0x748c48cb);
  check(t, 600, true, 0x05f33ef3);
}

static void test_cbdash(void) {
  uint32_t len;
  const uint8_t *f = file(cbdash_sid_blob, &len);
  const Tune t = {"cbdash", f, len, 0, 0, 0, 0, 0, 0};
  check(t, 600, false, 0xedf9ac59);
}

static void test_gng(void) {
  uint32_t len;
  const uint8_t *f = file(gng_sid_blob, &len);
  const Tune t = {"gng", f, len, 0x1540, 0xc000, 0x4000, 0x0d00, 0, 0};
  check(t, 600, false, 0x8ad36364);
}

static void test_contra(void) {
  uint32_t len;
  const uint8_t *f = file(contra_sid_blob, &len);
  const Tune t = {"contra", f, len, 0x1000, 0, 0, 0, 0x04f1, 9};
  check(t, 600, false, 0xdc702390);
  check(t, 600, true, 0xa58bfd87);
}

static void test_marble(void) {
  uint32_t len;
  const uint8_t *f = file(marble_sid_blob, &len);
  const Tune t = {"marble", f, len, MARBLE_SID_RAM, 0x0700, MARBLE_SID_ALIAS, 0x400, 0, 0};
  check(t, 600, false, 0x687f94e9);
}
#endif

int main(int, char **) {
  UNITY_BEGIN();
#ifdef HAVE_ROM
  Arena::init();
  RUN_TEST(test_bublbobl);
  RUN_TEST(test_commando);
  RUN_TEST(test_cbdash);
  RUN_TEST(test_gng);
  RUN_TEST(test_contra);
  RUN_TEST(test_marble);
#endif
  return UNITY_END();
}
