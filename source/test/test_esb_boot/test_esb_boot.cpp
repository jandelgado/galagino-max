#include <stdio.h>
#include <string.h>
#include <unity.h>

// The Empire Strikes Back boots on the Star Wars board: attract runs, the
// slapstic switches banks, the AVG gets display lists and the main CPU
// never leaves ROM. ROM headers come from romconv; without them the tests
// are skipped.
#if __has_include("../../src/machines/esb/esb_rom.h")
#define HAVE_ROM 1
#define GAME_ESB
#include "../../src/emulation/lzma/LzmaDec.c"
#include "../../src/emulation/arena.cpp"
#include "../../src/cpus/m6809/m6809.c"
#include "../../src/emulation/vector2d.cpp"
#include "../../src/emulation/avg.cpp"
#include "../../src/emulation/pokey.cpp"
#include "../../src/emulation/tms5220.cpp"
#include "../../src/machines/starwars/starwars_math.cpp"
#define private public
#define protected public
#include "../../src/machines/starwars/starwars_board.cpp"
#include "../../src/machines/esb/esb.cpp"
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
static esb *machine;
static unsigned int keys;

unsigned int Input::buttons_get(void) { return keys; }
bool Input::demoSoundsOff(void) { return false; }
extern "C" void ResetZ80(Z80 *) {}
unsigned char m6809_read(m6809_state *s, uint16_t a) { return machine->m6809_read(s, a); }
unsigned char m6809_read_opcode(m6809_state *s, uint16_t a) { return machine->m6809_read_opcode(s, a); }
void m6809_write(m6809_state *s, uint16_t a, uint8_t v) { machine->m6809_write(s, a, v); }

// the machine's lifecycle as emulation_start() runs it
static void boot() {
  static bool arena = false;
  if (!arena) {
    Arena::init();
    arena = true;
  }
  delete machine;
  machine = nullptr;
  Arena::reset();
  Arena::reserve(&esb_arena_plan);
  machine = new esb();
  machine->init(&input, frame_buffer, sprites, memory);
  machine->reset();
  machine->start();
  machine->start();
}

// main CPU program counter in ROM or the vector ROM (0x3000-0x3fff never runs)
static bool pc_in_rom(uint16_t pc) { return pc >= 0x6000; }

static void test_attract(void) {
  boot();
  uint8_t bank = machine->slapstic.bank();
  int switches = 0, max_lines = 0;
  for (int f = 0; f < 3600; f++) {
    machine->run_frame();
    TEST_ASSERT_TRUE_MESSAGE(pc_in_rom(machine->main_cpu.PC), "main CPU left ROM");
    if (machine->slapstic.bank() != bank) {
      bank = machine->slapstic.bank();
      switches++;
    }
    const int lines = machine->go_list->data.count;
    max_lines = lines > max_lines ? lines : max_lines;
  }
  // idle loops skipped: the CPUs execute only part of the emulated cycles
  const double main_run = (double)machine->main_cpu.total_cycles / machine->main_cycles;
  const double sound_run = (double)machine->sound_cpu.total_cycles / machine->sound_cycles;
  printf("esb attract: %d slapstic switches, max %d lines, started %d, executed main %.2f sound %.2f\n",
         switches, max_lines, machine->game_started, main_run, sound_run);
  TEST_ASSERT_TRUE(main_run < 0.95);
  TEST_ASSERT_TRUE(sound_run < 0.5);
  TEST_ASSERT_TRUE(machine->game_started);
  TEST_ASSERT_GREATER_THAN(10, switches);
  TEST_ASSERT_GREATER_THAN(200, max_lines);
}

// Random play through several games: the slapstic alt sequence at 0x9063
// (LDA 0,X dummy reads) must select its bank, else the main CPU returns
// into the wrong bank and runs off into RAM within seconds of play.
static void test_play(void) {
  for (uint32_t run = 1; run <= 3; run++) {
    boot();
    uint32_t seed = run, last_seq = 0;
    static const unsigned int dirs[5] = {0, BUTTON_UP, BUTTON_DOWN, BUTTON_LEFT, BUTTON_RIGHT};
    unsigned int dir = 0;
    int stuck = 0;
    for (int f = 0; f < 9000; f++) {
      seed = seed * 1664525u + 1013904223u;
      if ((seed >> 28) == 0) {
        dir = dirs[(seed >> 20) % 5];
      }
      keys = (f % 3000 >= 200 && f % 3000 < 206) ? BUTTON_COIN : 0;
      keys |= (f % 3000 >= 300 && f % 3000 < 306) ? BUTTON_START : 0;
      keys |= f > 400 ? dir : 0;
      keys |= (f > 400 && ((seed >> 16) & 15) == 0) ? BUTTON_FIRE : 0;
      machine->run_frame();
      TEST_ASSERT_TRUE_MESSAGE(pc_in_rom(machine->main_cpu.PC), "main CPU left ROM");

      // a display list at least every 3 s
      const uint32_t q = machine->go_list->seq.load();
      stuck = q == last_seq ? stuck + 1 : 0;
      last_seq = q;
      TEST_ASSERT_LESS_THAN_MESSAGE(180, stuck, "no display list");
    }
  }
  keys = 0;
}
#endif

int main(int, char **) {
  UNITY_BEGIN();
#ifdef HAVE_ROM
  RUN_TEST(test_attract);
  RUN_TEST(test_play);
#endif
  return UNITY_END();
}
