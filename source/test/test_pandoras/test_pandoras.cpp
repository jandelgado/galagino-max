#include <stdio.h>
#include <string.h>
#include <unity.h>

// Pandora's Palace: memory maps, inputs, sound ports, idle skip and video as
// in MAME's driver. RAM, sound registers and frames hash to values recorded
// from code whose render matched MAME snapshots pixel for pixel. ROM headers
// come from romconv (./convert.sh pandoras): without them the tests are
// skipped.
#if __has_include("../../src/machines/pandoras/pandoras_rom_main.h")
#define HAVE_ROM 1
#define ENABLE_PANDORAS
#include "../../src/emulation/lzma/LzmaDec.c"
#include "../../src/emulation/arena.cpp"
#include "../../src/emulation/blit.cpp"
#include "../../src/cpus/m6809/m6809.c"
#include "../../src/cpus/z80/Z80.c"
#define Z80_TABLES_INCLUDED
#include "../../src/emulation/z80_step.cpp"
#include "../../src/cpus/i8048/i8048.c"
#include "../../src/emulation/ay8910.cpp"
// 6809 cycles the machine really ran, per CPU
static const m6809_state *counted_cpu;
static uint32_t counted_cycles;
static int counted_step(m6809_state *s, char count) {
  const int c = m6809_step(s, count);
  counted_cycles += s == counted_cpu ? c : 0;
  return c;
}
#define m6809_step counted_step
#define private public
#define protected public
#include "../../src/emulation/i8039_dac.cpp"
#include "../../src/machines/mappedZ80.cpp"
#include "../../src/machines/pandoras/pandoras.cpp"
#undef private
#undef protected
#undef m6809_step
#include "../frame_trace.h"
#include "../audio_trace.h"
#endif

void setUp(void) {}
void tearDown(void) {}

#ifdef HAVE_ROM
static Input input;
static uint16_t frame_buffer[224 * 8];
static sprite_S sprites[128];
static unsigned char memory[RAMSIZE];
static pandoras *machine;
static unsigned int keys;

// i8039 commands, as the Z80 sends and the i8039 reads them
struct Commands {
  uint8_t v[1024];
  int n;
  void add(uint8_t c) {
    if (n < 1024) {
      v[n++] = c;
    }
  }
};
static Commands sent, received;

unsigned int Input::buttons_get(void) { return keys; }
bool Input::demoSoundsOff(void) { return false; }
unsigned char m6809_read(m6809_state *s, uint16_t a) { return machine->m6809_read(s, a); }
unsigned char m6809_read_opcode(m6809_state *s, uint16_t a) { return machine->m6809_read_opcode(s, a); }
void m6809_write(m6809_state *s, uint16_t a, uint8_t v) { machine->m6809_write(s, a, v); }
void i8048_port_write(i8048_state_S *s, unsigned char p, unsigned char v) { machine->wrI8048_port(s, p, v); }
unsigned char i8048_port_read(i8048_state_S *s, unsigned char p) { return machine->rdI8048_port(s, p); }
unsigned char i8048_rom_read(i8048_state_S *s, unsigned short a) { return machine->rdI8048_rom(s, a); }
unsigned char i8048_xdm_read(i8048_state_S *s, unsigned char a) {
  const uint8_t v = machine->rdI8048_xdm(s, a);
  received.add(v);
  return v;
}
void i8048_xdm_write(i8048_state_S *, unsigned char, unsigned char) {}
extern "C" {
unsigned char OpZ80_INL(unsigned short a) { return machine->opZ80(a); }
unsigned char OpPrefixZ80_INL(unsigned short a) { return machine->opPrefixZ80(a); }
unsigned char RdZ80(unsigned short a) { return machine->rdZ80(a); }
void WrZ80(unsigned short a, unsigned char v) {
  if (a == 0xa000) {
    sent.add(v);
  }
  machine->wrZ80(a, v);
}
unsigned char InZ80(unsigned short p) { return machine->inZ80(p); }
void OutZ80(unsigned short p, unsigned char v) { machine->outZ80(p, v); }
void PatchZ80(Z80 *) {}
word LoopZ80(Z80 *) { return INT_NONE; }
}

static const int BOOT_FRAMES = 420;    // RAM test and cross hatch over, title on screen
static const int DEMO_FRAMES = 1200;   // in the stage 1 demo

// the machine's lifecycle as emulation_start() runs it
static void boot(void) {
  static bool arena = false;
  if (!arena) {
    Arena::init();
    arena = true;
  }
  delete machine;
  machine = nullptr;
  Arena::reset();
  machine = new pandoras();
  machine->init(&input, frame_buffer, sprites, memory);
  machine->reset();
  machine->start();
  machine->start();
  keys = 0;
}

static void runFrames(int n) {
  for (int f = 0; f < n; f++) {
    machine->run_frame();
  }
}

static uint8_t mainRead(uint16_t a) { return m6809_peek(&machine->main_cpu, a); }
static uint8_t subRead(uint16_t a) { return m6809_peek(&machine->sub_cpu, a); }

// as the core: through the map, else the handler
static void write6809(m6809_state *s, uint16_t a, uint8_t v) {
  uint8_t *page = s->map->write[a >> MEM_PAGE_SHIFT];
  if (page) {
    page[a & MEM_PAGE_MASK] = v;
    return;
  }
  machine->m6809_write(s, a, v);
}
static void mainWrite(uint16_t a, uint8_t v) { write6809(&machine->main_cpu, a, v); }
static void subWrite(uint16_t a, uint8_t v) { write6809(&machine->sub_cpu, a, v); }

static void test_memory_map(void) {
  boot();
  const uint8_t *main = machine->pandoras_rom_main.data(), *sub = machine->pandoras_rom_sub.data();
  TEST_ASSERT_EQUAL_HEX8(main[0], mainRead(0x8000));
  TEST_ASSERT_EQUAL_HEX8(main[0x7fff], mainRead(0xffff));
  TEST_ASSERT_EQUAL_HEX8(sub[0], subRead(0xe000));
  TEST_ASSERT_EQUAL_HEX8(sub[0x1fff], subRead(0xffff));
  TEST_ASSERT_EQUAL_HEX8(0x00, mainRead(0x4000));  // empty diagnostic socket
  TEST_ASSERT_EQUAL_HEX8(0x00, subRead(0x1e00));   // unmapped, the game polls it

  static const uint16_t COMMON[] = {0x0000, 0x0fff, 0x1000, 0x13ff, 0x1400, 0x17ff};
  for (uint16_t a : COMMON) {
    mainWrite(a, 0x5a);
    TEST_ASSERT_EQUAL_HEX8(0x5a, subRead(a));
    subWrite(a, 0xa5);
    TEST_ASSERT_EQUAL_HEX8(0xa5, mainRead(a));
  }
  mainWrite(0x67fe, 0x12);
  TEST_ASSERT_EQUAL_HEX8(0x12, subRead(0xc7fe));
  subWrite(0xc001, 0x34);
  TEST_ASSERT_EQUAL_HEX8(0x34, mainRead(0x6001));

  // sound Z80
  TEST_ASSERT_EQUAL_HEX8(machine->pandoras_rom_sound.data()[0x1fff], machine->rdZ80(0x1fff));
  machine->wrZ80(0x23ff, 0x77);
  TEST_ASSERT_EQUAL_HEX8(0x77, machine->rdZ80(0x23ff));
  mainWrite(0x1e00, 0x99);
  TEST_ASSERT_EQUAL_HEX8(0x99, machine->rdZ80(0x4000));
}

static uint8_t port(uint16_t addr, unsigned int k) {
  keys = k;
  const uint8_t v = subRead(addr);
  keys = 0;
  return v;
}

static void test_inputs(void) {
  static const uint16_t DSW1 = 0x1800, SYSTEM = 0x1a00, P1 = 0x1a01, P2 = 0x1a02, DSW3 = 0x1a03,
                        DSW2 = 0x1c00;
  boot();
  TEST_ASSERT_EQUAL_HEX8(0xff, port(DSW1, 0));
  TEST_ASSERT_EQUAL_HEX8(0x5b, port(DSW2, 0));
  TEST_ASSERT_EQUAL_HEX8(0xff, port(DSW3, 0));
  TEST_ASSERT_EQUAL_HEX8(0xff, port(SYSTEM, 0));
  TEST_ASSERT_EQUAL_HEX8(0xff, port(P1, 0));
  TEST_ASSERT_EQUAL_HEX8(0xff, port(P2, BUTTON_FIRE | BUTTON_LEFT));
  TEST_ASSERT_EQUAL_HEX8(0xfe, port(SYSTEM, BUTTON_COIN));
  TEST_ASSERT_EQUAL_HEX8(0xf7, port(SYSTEM, BUTTON_START));
  TEST_ASSERT_EQUAL_HEX8(0xfe, port(P1, BUTTON_LEFT));
  TEST_ASSERT_EQUAL_HEX8(0xfd, port(P1, BUTTON_RIGHT));
  TEST_ASSERT_EQUAL_HEX8(0xfb, port(P1, BUTTON_UP));
  TEST_ASSERT_EQUAL_HEX8(0xf7, port(P1, BUTTON_DOWN));
  TEST_ASSERT_EQUAL_HEX8(0xef, port(P1, BUTTON_FIRE));
}

static void test_sound_ports(void) {
  boot();
  machine->wrZ80(0x6000, 7);
  machine->wrZ80(0x6002, 0x38);
  TEST_ASSERT_EQUAL_HEX8(0x38, machine->rdZ80(0x6001));

  // port A: P2 bit 5; port B: Z80 cycles / 512, 4 bits
  machine->wrI8048_port(nullptr, 2, 0xa0);
  machine->wrZ80(0x6000, 14);
  TEST_ASSERT_EQUAL_HEX8(0x01, machine->rdZ80(0x6001));
  machine->wrI8048_port(nullptr, 2, 0x80);
  TEST_ASSERT_EQUAL_HEX8(0x00, machine->rdZ80(0x6001));
  machine->wrZ80(0x6000, 15);
  machine->snd_cycles = 512 * 18 + 511;
  TEST_ASSERT_EQUAL_HEX8(0x02, machine->rdZ80(0x6001));

  // i8039 INT: 8000, seen once the latch (its bus) holds the command that
  // the game writes next; cleared by P2 bit 7 = 0
  machine->wrZ80(0x8000, 0);
  machine->wrZ80(0xa000, 0x42);
  TEST_ASSERT_EQUAL(0, machine->dac.cpu.notINT);
  TEST_ASSERT_EQUAL_HEX8(0x42, machine->rdI8048_xdm(nullptr, 0));
  machine->wrI8048_port(nullptr, 2, 0x00);
  TEST_ASSERT_EQUAL(1, machine->dac.cpu.notINT);
  machine->wrZ80(0xa000, 0x43);
  TEST_ASSERT_EQUAL(1, machine->dac.cpu.notINT);
}

// The Z80 sends a note 3 lines after its waveform: the i8039 reads every
// command once and in order, as in MAME
static void test_sound_commands(void) {
  static const int FRAMES = 6000;
  boot();
  sent.n = received.n = 0;
  uint32_t seed = TRACE_SEED;
  for (int f = 0; f < FRAMES; f++) {
    keys = f >= BOOT_FRAMES ? traceKeys(f - BOOT_FRAMES, seed) : 0;
    machine->run_frame();
  }
  keys = 0;
  printf("i8039 commands: sent %d, received %d\n", sent.n, received.n);
  TEST_ASSERT_GREATER_THAN(100, sent.n);
  TEST_ASSERT_LESS_THAN(1024, sent.n);
  TEST_ASSERT_EQUAL(sent.n, received.n);
  TEST_ASSERT_EQUAL_HEX8_ARRAY(sent.v, received.v, sent.n);
}

static void test_irq_enable(void) {
  boot();
  mainWrite(0x1800, 1);
  subWrite(0x1806, 1);
  TEST_ASSERT_TRUE(machine->main_irq_enable && machine->sub_irq_enable);
  machine->main_cpu.irq_pending = machine->sub_cpu.irq_pending = 1;
  mainWrite(0x1800, 0);
  TEST_ASSERT_EQUAL(0, machine->main_cpu.irq_pending);
  TEST_ASSERT_EQUAL(1, machine->sub_cpu.irq_pending);
  subWrite(0x1806, 0);
  TEST_ASSERT_EQUAL(0, machine->sub_cpu.irq_pending);
}

// FIRQ to the other CPU when the register goes from 0 to nonzero
static void test_firq(void) {
  boot();
  mainWrite(0x2000, 1);
  TEST_ASSERT_EQUAL(1, machine->sub_cpu.firq_pending);
  machine->sub_cpu.firq_pending = 0;
  mainWrite(0x2000, 1);
  TEST_ASSERT_EQUAL(0, machine->sub_cpu.firq_pending);
  mainWrite(0x2000, 0);
  mainWrite(0x2000, 1);
  TEST_ASSERT_EQUAL(1, machine->sub_cpu.firq_pending);

  // taken at once, without an IRQ; masked: stays pending
  static const uint16_t MAIN_FIRQ = 0x83d2;
  m6809_state &a = machine->main_cpu;
  subWrite(0xa000, 1);
  a.CC |= M6809_CC_F;
  a.CC &= ~M6809_CC_I;
  const uint16_t pc = a.PC;
  machine->pollInterrupts(a);
  TEST_ASSERT_EQUAL_HEX16(pc, a.PC);
  TEST_ASSERT_EQUAL(1, a.firq_pending);
  a.CC &= ~M6809_CC_F;
  machine->pollInterrupts(a);
  TEST_ASSERT_EQUAL_HEX16(MAIN_FIRQ, a.PC);
  TEST_ASSERT_EQUAL(0, a.firq_pending | a.irq_pending);
}

static const uint8_t CWAI_STATE = 2;  // m6809_state::halted

// B waits in CWAI; Q7 low holds it in reset, high starts it at its vector
static void test_sub_reset(void) {
  boot();
  TEST_ASSERT_TRUE(machine->sub_held);  // the latch powers up at 0
  runFrames(DEMO_FRAMES);
  TEST_ASSERT_FALSE(machine->sub_held);
  TEST_ASSERT_EQUAL(CWAI_STATE, machine->sub_cpu.halted);

  mainWrite(0x1807, 1);  // already high: no reset
  TEST_ASSERT_EQUAL(CWAI_STATE, machine->sub_cpu.halted);

  mainWrite(0x1807, 0);
  counted_cpu = &machine->sub_cpu;
  counted_cycles = 0;
  machine->run_frame();
  TEST_ASSERT_EQUAL(0, counted_cycles);
  mainWrite(0x1807, 1);
  TEST_ASSERT_FALSE(machine->sub_held);
  TEST_ASSERT_EQUAL(0, machine->sub_cpu.halted);
  TEST_ASSERT_EQUAL_HEX16(0xe000, machine->sub_cpu.PC);
}

// written after run_frame(): on the screen only after the next one
static void test_snapshot(void) {
  static const uint16_t VRAM = 0x1400, CRAM = 0x1000, SPRITE = 0x0800;
  boot();
  runFrames(DEMO_FRAMES);
  machine->prepare_frame();
  const uint8_t v = machine->video.vram[0], c = machine->video.cram[0],
                s = machine->video.sprites[0], y = machine->video.scroll_y;
  // both CPUs off, so that only the test writes
  machine->main_irq_enable = machine->sub_irq_enable = 0;
  machine->main_cpu.halted = machine->sub_cpu.halted = CWAI_STATE;
  machine->run_frame();
  mainWrite(VRAM, v ^ 0xff);
  mainWrite(CRAM, c ^ 0xff);
  mainWrite(SPRITE, s ^ 0xff);
  mainWrite(0x1a00, y ^ 0xff);
  machine->prepare_frame();
  TEST_ASSERT_EQUAL_HEX8(v, machine->video.vram[0]);
  TEST_ASSERT_EQUAL_HEX8(c, machine->video.cram[0]);
  TEST_ASSERT_EQUAL_HEX8(s, machine->video.sprites[0]);
  TEST_ASSERT_EQUAL_HEX8(y, machine->video.scroll_y);
  machine->run_frame();
  machine->prepare_frame();
  TEST_ASSERT_EQUAL_HEX8(v ^ 0xff, machine->video.vram[0]);
  TEST_ASSERT_EQUAL_HEX8(c ^ 0xff, machine->video.cram[0]);
  TEST_ASSERT_EQUAL_HEX8(s ^ 0xff, machine->video.sprites[0]);
  TEST_ASSERT_EQUAL_HEX8(y ^ 0xff, machine->video.scroll_y);
}

static uint32_t cyclesPerFrame(const m6809_state *cpu, int frames, uint32_t &seed, bool play) {
  counted_cpu = cpu;
  counted_cycles = 0;
  for (int f = 0; f < frames; f++) {
    keys = play ? traceKeys(DEMO_FRAMES + f, seed) : 0;
    machine->run_frame();
  }
  keys = 0;
  return counted_cycles / frames;
}

// 51200 cycles per frame each; the wait loops are not stepped
static void test_idle_skip(void) {
  static const int FRAMES = 600;
  static const uint32_t MAX_CYCLES = 51200 * 40 / 100;

  boot();
  uint32_t seed = TRACE_SEED;
  runFrames(DEMO_FRAMES);
  const uint32_t a = cyclesPerFrame(&machine->main_cpu, FRAMES, seed, false);
  const uint32_t b = cyclesPerFrame(&machine->sub_cpu, FRAMES, seed, false);

  boot();
  for (int f = 0; f < DEMO_FRAMES; f++) {
    keys = f < BOOT_FRAMES ? 0 : traceKeys(f - BOOT_FRAMES, seed);
    machine->run_frame();
  }
  const uint32_t play = cyclesPerFrame(&machine->main_cpu, FRAMES, seed, true);
  printf("cycles per frame: main %u, sub %u, main in play %u\n", a, b, play);
  TEST_ASSERT_LESS_THAN(MAX_CYCLES, a);
  TEST_ASSERT_LESS_THAN(MAX_CYCLES, b);
  TEST_ASSERT_LESS_THAN(MAX_CYCLES, play);
}

static uint32_t mainLineCycles(void) {
  counted_cpu = &machine->main_cpu;
  counted_cycles = 0;
  machine->runMain();
  return counted_cycles;
}

// A sleeps until its IRQ or until B writes the shared RAM
static void test_idle_wakes_on_shared_write(void) {
  boot();
  runFrames(DEMO_FRAMES);
  TEST_ASSERT_EQUAL(0, mainLineCycles());
  subWrite(0xc7f0, 0);
  TEST_ASSERT_GREATER_THAN(0, mainLineCycles());  // one pass runs
  mainLineCycles();
  TEST_ASSERT_EQUAL(0, mainLineCycles());
}

// Screen wipes wait in CWAI (8572, 8927, 8946)
static void test_main_sleeps_in_cwai(void) {
  boot();
  runFrames(DEMO_FRAMES);
  machine->main_cpu.PC = 0x8574;   // outside the idle loop
  machine->main_cpu.irq_pending = machine->main_cpu.firq_pending = 0;
  machine->main_cpu.halted = CWAI_STATE;
  TEST_ASSERT_EQUAL(0, mainLineCycles());
}

static uint32_t stateHash(bool play) {
  static const int FRAMES = 6000;
  boot();
  uint32_t seed = TRACE_SEED;
  for (int f = 0; f < FRAMES; f++) {
    keys = play && f >= BOOT_FRAMES ? traceKeys(f - BOOT_FRAMES, seed) : 0;
    machine->run_frame();
  }
  keys = 0;
  TEST_ASSERT_TRUE(machine->game_started);

  uint32_t h = frameBytesHash(2166136261u, memory, sizeof(memory));
  for (int r = 0; r < Ay8910::REG_COUNT; r++) {
    const uint8_t v = machine->ay[0].read(r);
    h = frameBytesHash(h, &v, 1);
  }
  printf("pandoras %d frames%s: 0x%08x\n", FRAMES, play ? " play" : "", h);
  return h;
}

static void test_attract_and_play(void) {
  TEST_ASSERT_EQUAL_HEX32(0x01666f7f, stateHash(false));
  TEST_ASSERT_EQUAL_HEX32(0x689253b6, stateHash(true));
}

static void test_frames(void) {
  boot();
  runFrames(BOOT_FRAMES);
  checkFrames("pandoras", machine, frame_buffer, keys, 0xd7f09378);
}

// What the game shows rarely or never: scroll, all tile flips and
// priorities, sprite codes past the 192 of the ROM, every sprite on screen
static void forceVideo(machineBase *, int n) {
  uint32_t seed = TRACE_SEED + n;
  machine->vblank.publish([&seed](pandoras::VideoState &v) {
    uint8_t *b = (uint8_t *)&v;
    for (uint32_t i = 0; i < sizeof(v); i++) {
      seed = seed * 1664525u + 1013904223u;
      b[i] = seed >> 24;
    }
  });
}

static void test_forced_frames(void) {
  boot();
  checkFrames("pandoras forced", machine, frame_buffer, keys, 0x92ca9ebb, forceVideo);
}

static void test_audio(void) {
  boot();
  checkAudio("pandoras", machine, keys, 0xc548339e, BOOT_FRAMES);
  boot();
  TEST_ASSERT_EQUAL(0, audioAtLimit(machine, keys, BOOT_FRAMES));
}

#ifdef LED_PIN
#include "../led_trace.h"

static void test_leds(void) {
  boot();
  checkLeds("pandoras", machine, keys, pandoras::MENU_LEDS, 0x4133cf81, 0x7f6ab504);
}
#endif
#endif

int main(int, char **) {
  UNITY_BEGIN();
#ifdef HAVE_ROM
  RUN_TEST(test_memory_map);
  RUN_TEST(test_inputs);
  RUN_TEST(test_sound_ports);
  RUN_TEST(test_sound_commands);
  RUN_TEST(test_irq_enable);
  RUN_TEST(test_firq);
  RUN_TEST(test_sub_reset);
  RUN_TEST(test_snapshot);
  RUN_TEST(test_idle_skip);
  RUN_TEST(test_idle_wakes_on_shared_write);
  RUN_TEST(test_main_sleeps_in_cwai);
  RUN_TEST(test_attract_and_play);
  RUN_TEST(test_frames);
  RUN_TEST(test_forced_frames);
  RUN_TEST(test_audio);
#ifdef LED_PIN
  RUN_TEST(test_leds);
#endif
#endif
  return UNITY_END();
}
