#include <stdio.h>
#include <string.h>
#include <unity.h>

// Hyper Sports: memory maps, inputs, sound board I/O, idle skips, video and
// sound on the real ROMs. Hashes were recorded from code whose render matched
// MAME snapshots pixel for pixel (attract, all seven events, random RAM) and
// whose SN76489, DAC and VLM5030 writes matched MAME's. ROM headers come from romconv (./convert.sh hyperspt): without
// them the tests are skipped.
#if __has_include("../../src/machines/hyperspt/hyperspt_rom_main.h")
#define HAVE_ROM 1
#define ENABLE_HYPERSPT
#include "../../src/emulation/lzma/LzmaDec.c"
#include "../../src/emulation/arena.cpp"
#include "../../src/emulation/blit.cpp"
#include "../../src/cpus/m6809/m6809.c"
#include "../../src/cpus/z80/Z80.c"
#define Z80_TABLES_INCLUDED
#include "../../src/emulation/z80_step.cpp"
#include "../../src/emulation/sn76489.cpp"
#include "../../src/emulation/vlm5030.cpp"
// count the instructions the machine asks its CPUs to run
static uint32_t main_steps, sound_steps;
static int countedM6809(m6809_state *s, char count) {
  main_steps += count;
  return m6809_step(s, count);
}
static int countedZ80(Z80 &z) {
  sound_steps++;
  return z80StepCycles(z);
}
#define m6809_step countedM6809
#define z80StepCycles countedZ80
#define private public
#define protected public
#include "../../src/machines/mappedZ80.cpp"
#include "../../src/machines/trackfld/trackfld_board.cpp"
#include "../../src/machines/hyperspt/hyperspt.cpp"
#undef private
#undef protected
#undef m6809_step
#undef z80StepCycles
#include "../frame_trace.h"
#include "../audio_trace.h"
#endif

void setUp(void) {}
void tearDown(void) {}

#ifdef HAVE_ROM
static Input input;
static unsigned short frame_buffer[256 * 8];
static sprite_S sprites[128];
static unsigned char memory[RAMSIZE];
static hyperspt *machine;
static unsigned int keys;
static bool demo_sounds_off;

unsigned int Input::buttons_get(void) { return keys; }
bool Input::demoSoundsOff(void) { return demo_sounds_off; }
unsigned char m6809_read(m6809_state *s, uint16_t a) { return machine->m6809_read(s, a); }
unsigned char m6809_read_opcode(m6809_state *s, uint16_t a) { return machine->m6809_read_opcode(s, a); }
void m6809_write(m6809_state *s, uint16_t a, uint8_t v) { machine->m6809_write(s, a, v); }
extern "C" {
unsigned char OpZ80_INL(unsigned short a) { return machine->opZ80(a); }
unsigned char OpPrefixZ80_INL(unsigned short a) { return machine->opPrefixZ80(a); }
unsigned char RdZ80(unsigned short a) { return machine->rdZ80(a); }
void WrZ80(unsigned short a, unsigned char v) { machine->wrZ80(a, v); }
unsigned char InZ80(unsigned short p) { return machine->inZ80(p); }
void OutZ80(unsigned short p, unsigned char v) { machine->outZ80(p, v); }
void PatchZ80(Z80 *) {}
word LoopZ80(Z80 *) { return INT_NONE; }
}

// the sound Z80 without its idle skip
class hypersptStepped : public hyperspt {
protected:
  void run_sound_line() override {
    sound_debt += SOUND_CYCLES_PER_FRAME;
    while (sound_debt > 0) {
      take_sound_irq();
      sound_steps++;
      sound_debt -= z80StepCycles(cpu[0]) * SOUND_DEBT_UNIT;
    }
  }
};

// the machine's lifecycle as emulation_start() runs it
template <class M> static void bootAs(void) {
  static bool arena = false;
  if (!arena) {
    Arena::init();
    arena = true;
  }
  delete machine;
  machine = nullptr;
  Arena::reset();
  Arena::reserve(&hyperspt_arena_plan);  // as main.cpp's switchTo()
  machine = new M();
  machine->init(&input, frame_buffer, sprites, memory);
  machine->reset();
  machine->start();
  machine->start();
}

static void boot(void) {
  keys = 0;
  demo_sounds_off = false;
  bootAs<hyperspt>();
}

static const uint32_t MAIN_STEPS_MAX = 3000;  // 25600 cycles are about 6700 instructions

static uint8_t peek(uint16_t a) { return m6809_peek(&machine->main_cpu, a); }

static void poke(uint16_t a, uint8_t v) {
  uint8_t *page = machine->main_map->writePage(a);
  TEST_ASSERT_NOT_NULL(page);
  page[a & MEM_PAGE_MASK] = v;
}

static void test_memory_map(void) {
  boot();
  const uint8_t *rom = machine->hyperspt_rom_main.data();
  TEST_ASSERT_EQUAL_HEX8(rom[0], peek(0x4000));
  TEST_ASSERT_EQUAL_HEX8(rom[0xbfff], peek(0xffff));

  static const uint16_t RAM[] = {0x1000, 0x10bf, 0x10c0, 0x10ff, 0x2000, 0x27ff,
                                 0x2800, 0x2fff, 0x3000, 0x37ff, 0x3800, 0x3fff};
  static const uint8_t COUNT = sizeof(RAM) / sizeof(RAM[0]);
  for (uint8_t i = 0; i < COUNT; i++) {
    poke(RAM[i], 0x40 + i);
  }

  const uint8_t *srom = machine->hyperspt_rom_sound.data();
  TEST_ASSERT_EQUAL_HEX8(srom[0], machine->rdZ80(0x0000));
  TEST_ASSERT_EQUAL_HEX8(srom[0x3fff], machine->rdZ80(0x3fff));
  machine->wrZ80(0x4000, 0x12);
  machine->wrZ80(0x4fff, 0x34);
  TEST_ASSERT_EQUAL_HEX8(0x12, machine->rdZ80(0x4000));
  TEST_ASSERT_EQUAL_HEX8(0x34, machine->rdZ80(0x4fff));

  for (uint8_t i = 0; i < COUNT; i++) {  // no overlap, also not with the sound RAM
    TEST_ASSERT_EQUAL_HEX8(0x40 + i, peek(RAM[i]));
  }
}

static uint8_t port(uint16_t addr, unsigned int k) {
  keys = k;
  const uint8_t v = peek(addr);
  keys = 0;
  return v;
}

static void test_inputs(void) {
  static const uint16_t DSW2 = 0x1600, SYSTEM = 0x1680, P1 = 0x1681, P3 = 0x1682, DSW1 = 0x1683;
  boot();
  TEST_ASSERT_EQUAL_HEX8(0x49, port(DSW2, 0));
  demo_sounds_off = true;
  TEST_ASSERT_EQUAL_HEX8(0x4d, port(DSW2, 0));
  TEST_ASSERT_EQUAL_HEX8(0xff, port(DSW1, ~0u));
  TEST_ASSERT_EQUAL_HEX8(0xff, port(P3, ~0u));
  TEST_ASSERT_EQUAL_HEX8(0xff, port(SYSTEM, 0));
  TEST_ASSERT_EQUAL_HEX8(0xfe, port(SYSTEM, BUTTON_COIN));
  TEST_ASSERT_EQUAL_HEX8(0xf7, port(SYSTEM, BUTTON_START));
  TEST_ASSERT_EQUAL_HEX8(0xff, port(P1, 0));
  TEST_ASSERT_EQUAL_HEX8(0xfb, port(P1, BUTTON_LEFT));
  TEST_ASSERT_EQUAL_HEX8(0xfe, port(P1, BUTTON_RIGHT));
  TEST_ASSERT_EQUAL_HEX8(0xfa, port(P1, BUTTON_A | BUTTON_B));  // skeet, both shots
  TEST_ASSERT_EQUAL_HEX8(0xfd, port(P1, BUTTON_FIRE));
}

static void test_latches(void) {
  boot();
  machine->m6809_write(&machine->main_cpu, 0x1500, 0x5a);
  TEST_ASSERT_EQUAL_HEX8(0x5a, machine->rdZ80(0x6000));
  machine->m6809_write(&machine->main_cpu, 0x1481, 1);
  TEST_ASSERT_TRUE(machine->snd_irq);
  machine->m6809_write(&machine->main_cpu, 0x1487, 1);
  TEST_ASSERT_TRUE(machine->irq_mask);
  machine->m6809_write(&machine->main_cpu, 0x1487, 0);
  TEST_ASSERT_FALSE(machine->irq_mask);
}

// 0x8000: timer in bits 0-1, one count per 1024 Z80 cycles (439.4 main
// cycles), VLM5030 BSY in bit 2
static void test_timer_and_bsy(void) {
  boot();
  static const uint32_t CYCLES[] = {0, 439, 440, 878, 879, 1319, 1758};
  static const uint8_t TIMER[] = {0, 0, 1, 1, 2, 3, 0};
  for (uint8_t i = 0; i < sizeof(TIMER); i++) {
    machine->main_cycles = CYCLES[i];
    TEST_ASSERT_EQUAL_HEX8(TIMER[i], machine->rdZ80(0x8000));
  }
  machine->wrZ80(0xa000, 0);     // phrase 0
  machine->wrZ80(0xc010, 0);     // ST high, then low: starts
  machine->wrZ80(0xc000, 0);
  TEST_ASSERT_EQUAL_HEX8(4, machine->rdZ80(0x8000) & 4);
  machine->wrZ80(0xc020, 0);     // RST
  TEST_ASSERT_EQUAL_HEX8(0, machine->rdZ80(0x8000) & 4);
}

static void test_dac(void) {
  boot();
  machine->wrZ80(0xe000, 0x33);
  TEST_ASSERT_EQUAL_HEX8(0x33, machine->dac);
}

// each idle loop, stepped once around, takes the cycles a skipped pass is
// charged and touches nothing
static void test_idle_pass_cycles(void) {
  static const uint16_t LOOPS[] = {0x0240, 0x0247, 0x0317, 0x031e};
  static const uint32_t TIMER[] = {879, 0, 440, 0};  // main cycles that keep it waiting
  boot();
  for (uint8_t i = 0; i < 4; i++) {
    machine->main_cycles = TIMER[i];
    machine->cpu[0].PC.W = LOOPS[i];
    TEST_ASSERT_TRUE(machine->sound_idle());
    int cycles = 0;
    for (int s = 0; s < 3; s++) {
      cycles += z80StepCycles(machine->cpu[0]);
    }
    TEST_ASSERT_EQUAL_HEX16(LOOPS[i], machine->cpu[0].PC.W);
    TEST_ASSERT_EQUAL_INT(IDLE_PASS_SOUND, cycles);
    machine->main_cycles = TIMER[i] ? 0 : 1319;  // the timer moves on: the loop ends
    TEST_ASSERT_FALSE(machine->sound_idle());
  }

  boot();
  uint32_t checked = 0;
  for (int f = 0; f < 2000 && checked < 10; f++) {
    machine->run_frame();
    for (int i = 0; i < 5000 && !machine->main_idle(); i++) {
      m6809_step(&machine->main_cpu, 1);
    }
    if (!machine->main_idle()) {
      continue;
    }
    m6809_state copy = machine->main_cpu;
    int cycles = 0;
    for (int i = 0; i < IDLE_PASS_INSTR; i++) {
      cycles += m6809_step(&copy, 1);
    }
    TEST_ASSERT_EQUAL_HEX16(machine->cfg.idle_pc, copy.PC);
    TEST_ASSERT_EQUAL_INT(IDLE_PASS_CYCLES, cycles);
    checked++;
  }
  TEST_ASSERT_EQUAL_UINT32(10, checked);
}

// RAM, main CPU registers and what the sound chips got
static uint32_t stateHash(void) {
  uint32_t h = frameBytesHash(2166136261u, memory, sizeof(memory));
  const m6809_state &c = machine->main_cpu;
  const uint32_t regs[] = {c.A, c.B, c.X, c.Y, c.U, c.S, c.PC, c.DP, c.CC, machine->main_cycles,
                           machine->soundlatch, machine->sn_latch, machine->dac, machine->snd_irq,
                           machine->sound_q, (uint32_t)machine->sound_debt, machine->cpu[0].PC.W};
  return frameBytesHash(h, regs, sizeof(regs));
}

static uint32_t playHash(int frames, bool play) {
  uint32_t seed = TRACE_SEED;
  for (int f = 0; f < frames; f++) {
    keys = play ? traceKeys(f, seed) : 0;
    machine->run_frame();
  }
  keys = 0;
  return stateHash();
}

// the skip changes nothing the game sees
static void test_idle_skip_exact(void) {
  static const int FRAMES = 3000;
  for (int play = 0; play < 2; play++) {
    boot();
    const uint32_t skipped = playHash(FRAMES, play);
    bootAs<hypersptStepped>();
    TEST_ASSERT_EQUAL_HEX32(playHash(FRAMES, play), skipped);
  }
}

// the wait loops are skipped: far fewer instructions run than on the board
static void test_idle_loops_skipped(void) {
  static const uint32_t FRAMES = 3000;
  boot();
  main_steps = sound_steps = 0;
  playHash(FRAMES, true);
  const uint32_t m = main_steps / FRAMES, s = sound_steps / FRAMES;
  bootAs<hypersptStepped>();
  sound_steps = 0;
  playHash(FRAMES, true);
  printf("instructions per frame: main %u, sound %u of %u\n", m, s, sound_steps / FRAMES);
  TEST_ASSERT_LESS_THAN_UINT32(MAIN_STEPS_MAX, m);
  TEST_ASSERT_LESS_THAN_UINT32(sound_steps / FRAMES * 3 / 4, s);
}

static void test_attract_and_play(void) {
  static const int FRAMES = 6000;
  boot();
  const uint32_t attract = playHash(FRAMES, false);
  TEST_ASSERT_TRUE(machine->game_started);
  boot();
  const uint32_t play = playHash(FRAMES, true);
  printf("hyperspt %d frames: 0x%08x, play 0x%08x\n", FRAMES, attract, play);
  TEST_ASSERT_EQUAL_HEX32(0xb5c5e4f0, attract);
  TEST_ASSERT_EQUAL_HEX32(0x590661d8, play);
}

// START held from the menu launch: the self-test passes, the title comes as
// without keys. COIN held with it (a real coin button) must not stop the boot.
static void test_held_start_at_boot(void) {
  static const int FRAMES = 700;
  static uint8_t vram[0x800];
  boot();
  for (int f = 0; f < FRAMES; f++) {
    machine->run_frame();
  }
  memcpy(vram, memory + HS_MEM_VRAM, sizeof(vram));

  boot();
  keys = BUTTON_START;
  for (int f = 0; f < FRAMES; f++) {
    machine->run_frame();
  }
  TEST_ASSERT_TRUE(machine->game_started);
  TEST_ASSERT_EQUAL_MEMORY(vram, memory + HS_MEM_VRAM, sizeof(vram));

  boot();
  keys = BUTTON_START | BUTTON_COIN;
  for (int f = 0; f < FRAMES; f++) {
    machine->run_frame();
  }
  TEST_ASSERT_TRUE(machine->game_started);
  keys = 0;
}

static void test_second_launch(void) {
  static const int FRAMES = 1500;
  boot();
  const uint32_t first = playHash(FRAMES, true);
  boot();
  TEST_ASSERT_EQUAL_HEX32(first, playHash(FRAMES, true));
}

static void test_frames(void) {
  boot();
  checkFrames("hyperspt", machine, frame_buffer, keys, 0x393f848d);
}

// what the game may never show: every code, color, flip, scroll and position
static void forceVideo(machineBase *, int n) {
  uint32_t seed = TRACE_SEED + n;
  machine->vblank.publish([&seed](hyperspt::VideoState &v) {
    uint8_t *b = (uint8_t *)&v;
    for (size_t i = 0; i < sizeof(v); i++) {
      seed = seed * 1664525u + 1013904223u;
      b[i] = seed >> 24;
    }
  });
}

static void test_forced_frames(void) {
  boot();
  checkFrames("hyperspt forced", machine, frame_buffer, keys, 0x111991a6, forceVideo);
}

// 240 columns show native x 8..247; a sprite past x 240 wraps to the left
static void test_sprite_wrap(void) {
  static const uint8_t X[] = {8, 241, 247, 248, 249, 250, 255, 0};
  static const int16_t OUT[] = {0, 233, 239, -999, -15, -14, -9, -8};  // -999: hidden
  for (uint8_t i = 0; i < sizeof(X); i++) {
    boot();
    memset(memory + HS_MEM_SPR, 0, 0xc0);
    const uint8_t spr[] = {0x20, 100, 0x12, X[i]};  // attribute, y, code, x
    memcpy(memory + HS_MEM_SPR, spr, sizeof(spr));
    machine->publish_video();
    machine->prepare_frame();
    TEST_ASSERT_EQUAL_INT(OUT[i] == -999 ? 0 : 1, machine->active_sprites);
    if (machine->active_sprites) {
      TEST_ASSERT_EQUAL_INT16(OUT[i], machine->sprite[0].x);
      TEST_ASSERT_EQUAL_INT16(241 - 100 - 16, machine->sprite[0].y);
      TEST_ASSERT_EQUAL_HEX16(0x112, machine->sprite[0].color_block << 8 | machine->sprite[0].code);
    }
  }
}

static void test_audio(void) {
  boot();
  checkAudio("hyperspt", machine, keys, 0xba768158);
  boot();
  TEST_ASSERT_EQUAL_UINT32(0, audioAtLimit(machine, keys));
}

// every phrase of the speech ROM speaks and ends; the table ends where
// phrase 0 starts
static void test_vlm_phrases(void) {
  boot();
  const uint8_t *rom = machine->rom.vlm;
  const int count = ((rom[0] << 8) | rom[1]) / 2;
  int speaking = 0, longest = 0;
  for (int p = 0; p < count; p++) {
    Vlm5030 vlm;
    vlm.reset(rom, VLM_ROM_SIZE);
    vlm.data_w(p * 2);
    vlm.st_w(true);
    vlm.st_w(false);
    int n = 0, peak = 0;
    while (vlm.bsy() && n < 3 * (int)VLM_HZ) {
      const int v = abs(vlm.sample() >> 6);
      peak = v > peak ? v : peak;
      n++;
    }
    TEST_ASSERT_FALSE_MESSAGE(vlm.bsy(), "phrase never ends");
    speaking += peak > 0;
    longest = n > longest ? n : longest;
  }
  printf("phrases: %d, speaking %d, longest %d samples\n", count, speaking, longest);
  TEST_ASSERT_EQUAL_INT(74, count);
  TEST_ASSERT_EQUAL_INT(73, speaking);  // phrase 72 is a pause
}

// SILENT_ATTRACT_MODE sets the DIP switch: attract silent, a game not. The
// self-test before it moves the DAC to 0 once.
static void test_silent_attract(void) {
  static const int ATTRACT = 6000, COIN = 100, START = 200, PLAY = 800, PRESS = 10;
  int16_t out[AUDIO_CHUNK];
  uint32_t attract = 0, play = 0;
  boot();
  demo_sounds_off = true;
  for (int f = 0; f < ATTRACT + PLAY; f++) {
    const int p = f - ATTRACT;
    keys = p >= COIN && p < COIN + PRESS ? BUTTON_COIN : 0;
    keys |= p >= START && p < START + PRESS ? BUTTON_START : 0;
    machine->run_frame();
    for (int c = 0; c < AUDIO_CHUNKS_PER_FRAME; c++) {
      machine->renderAudio(out, AUDIO_CHUNK);
      for (int i = 0; i < AUDIO_CHUNK && machine->game_started; i++) {
        (p < 0 ? attract : play) += out[i] != 0;
      }
    }
  }
  keys = 0;
  printf("audible samples: attract %u, play %u\n", attract, play);
  TEST_ASSERT_EQUAL_UINT32(0, attract);
  TEST_ASSERT_GREATER_THAN_UINT32(0, play);
}

#ifdef LED_PIN
#include "../led_trace.h"

static void test_leds_speech(void) {
  CRGB leds[NUM_LEDS];
  boot();
  machine->gameLeds(leds);
  TEST_ASSERT_EQUAL_MEMORY(hyperspt::MENU_LEDS, leds, sizeof(leds));
  machine->wrZ80(0xa000, 0);
  machine->wrZ80(0xc010, 0);
  machine->wrZ80(0xc000, 0);
  machine->gameLeds(leds);
  for (int i = 0; i < NUM_LEDS; i++) {
    TEST_ASSERT_EQUAL_MEMORY(&HYPERSPT_LED_GOLD, &leds[i], sizeof(CRGB));
  }
}

static void test_leds(void) {
  boot();
  checkLeds("hyperspt", machine, keys, hyperspt::MENU_LEDS, 0x90f92c45, 0xd298c745);
}
#endif
#endif

int main(int, char **) {
  UNITY_BEGIN();
#ifdef HAVE_ROM
  RUN_TEST(test_memory_map);
  RUN_TEST(test_inputs);
  RUN_TEST(test_latches);
  RUN_TEST(test_timer_and_bsy);
  RUN_TEST(test_dac);
  RUN_TEST(test_idle_pass_cycles);
  RUN_TEST(test_idle_skip_exact);
  RUN_TEST(test_idle_loops_skipped);
  RUN_TEST(test_attract_and_play);
  RUN_TEST(test_held_start_at_boot);
  RUN_TEST(test_second_launch);
  RUN_TEST(test_frames);
  RUN_TEST(test_forced_frames);
  RUN_TEST(test_sprite_wrap);
  RUN_TEST(test_audio);
  RUN_TEST(test_vlm_phrases);
  RUN_TEST(test_silent_attract);
#ifdef LED_PIN
  RUN_TEST(test_leds_speech);
  RUN_TEST(test_leds);
#endif
#endif
  return UNITY_END();
}
