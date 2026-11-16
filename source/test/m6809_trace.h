#ifndef TEST_M6809_TRACE_H
#define TEST_M6809_TRACE_H

// Boots a 6809 machine class on the host as emulation_start() does and
// hashes what it did: CPU registers, RAM and sound registers after a run in
// attract or with coin, start, stick and fire input. A change of the memory
// handlers or the CPU core must keep every hash. Include after the machine
// .cpp; the test hashes its machine's extra state on top.

#include <stddef.h>
#include <stdint.h>
#include <string.h>
#include "../src/machines/machineBase.h"

static Input input;
static unsigned short frame_buffer[240 * 8];
static sprite_S sprites[128];
static unsigned char memory[RAMSIZE];
static machineBase *machine;
static unsigned int keys;

unsigned int Input::buttons_get(void) { return keys; }
extern "C" void ResetZ80(Z80 *) {}
unsigned char m6809_read(m6809_state *s, uint16_t a) { return machine->m6809_read(s, a); }
unsigned char m6809_read_opcode(m6809_state *s, uint16_t a) {
  return machine->m6809_read_opcode(s, a);
}
void m6809_write(m6809_state *s, uint16_t a, uint8_t v) { machine->m6809_write(s, a, v); }

// FNV-1a
static uint32_t traceHash(uint32_t h, const void *p, uint32_t n) {
  const uint8_t *b = (const uint8_t *)p;
  for (uint32_t i = 0; i < n; i++) {
    h = (h ^ b[i]) * 16777619u;
  }
  return h;
}

// registers and interrupt state, field by field (no padding bytes)
static uint32_t cpuHash(uint32_t h, const m6809_state &s) {
  const uint8_t r8[] = {s.A, s.B, s.DP, s.CC, s.irq_pending, s.firq_pending, s.nmi_pending,
                        s.nmi_armed, s.halted};
  const uint16_t r16[] = {s.X, s.Y, s.U, s.S, s.PC};
  const int cycles[] = {s.cycles, s.total_cycles};
  h = traceHash(h, r8, sizeof(r8));
  h = traceHash(h, r16, sizeof(r16));
  return traceHash(h, cycles, sizeof(cycles));
}

// the machine's lifecycle as emulation_start() runs it
template <class M> static M *boot(void) {
  static bool arena = false;
  if (!arena) {
    Arena::init();
    arena = true;
  }
  delete machine;
  machine = nullptr;
  Arena::reset();  // as the menu does between games
  M *m = new M();
  machine = m;
  machine->init(&input, frame_buffer, sprites, memory);
  machine->reset();
  machine->start();
  machine->start();
  return m;
}

// The WSG registers moved from soundregs into memory at `wsg` (shared RAM
// page), `moved` bytes from there on were outside memory before (gaplus
// 15XX RAM: the test hashes them itself). Hashed in the recorded layout.
struct WsgMove {
  int32_t wsg;  // -1: registers in soundregs
  uint16_t moved;
};
static const WsgMove WSG_IN_SOUNDREGS = {-1, 0};
static const uint16_t WSG_REGS = 0x40;

// runs `frames` frames, then hashes RAM and sound registers
static uint32_t runHash(int frames, bool play, WsgMove move = WSG_IN_SOUNDREGS) {
  static const unsigned int DIRS[4] = {BUTTON_UP, BUTTON_DOWN, BUTTON_LEFT, BUTTON_RIGHT};

  uint32_t seed = 3;
  for (int f = 0; f < frames; f++) {
    keys = 0;
    if (play) {
      seed = seed * 1664525u + 1013904223u;
      keys = f % 2400 >= 400 && f % 2400 < 410 ? BUTTON_COIN : 0;
      keys |= f % 2400 >= 500 && f % 2400 < 510 ? BUTTON_START : 0;
      keys |= f % 2400 > 600 ? DIRS[(seed >> 20) & 3] : 0;
      keys |= f % 2400 > 600 && ((seed >> 24) & 3) == 0 ? BUTTON_FIRE : 0;
    }
    machine->run_frame();
  }
  keys = 0;

  static uint8_t ram[RAMSIZE];
  uint8_t regs[sizeof(machine->soundregs)];
  memcpy(ram, memory, sizeof(ram));
  memcpy(regs, machine->soundregs, sizeof(regs));
  if (move.wsg >= 0) {
    memcpy(regs, memory + move.wsg, WSG_REGS);
    memset(ram + move.wsg, 0, move.moved);
  }
  const uint32_t h = traceHash(2166136261u, ram, sizeof(ram));
  return traceHash(h, regs, sizeof(regs));
}

static void checkHash(const char *name, int frames, bool play, uint32_t h, uint32_t expect) {
  printf("%s %d frames%s: hash 0x%08x, started %d\n", name, frames, play ? " play" : "", h,
         machine->game_started);
#ifndef FRAME_RECORD  // -D FRAME_RECORD: print the hash only
  TEST_ASSERT_EQUAL_HEX32(expect, h);
  TEST_ASSERT_TRUE(machine->game_started);
#endif
}

#endif
