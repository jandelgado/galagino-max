#include "z80_step.h"
#include "../hal/hal_attr.h"

// Z80 opcode cycle table (static in Tables.h). A host test that includes
// Z80.c, and with it Tables.h, into the same translation unit defines
// Z80_TABLES_INCLUDED.
#ifndef Z80_TABLES_INCLUDED
#include "../cpus/z80/Tables.h"
#endif

extern "C" unsigned char OpZ80_INL(unsigned short Addr);

static const uint8_t OP_EI = 0xfb;
static const int MIN_STEP_CYCLES = 4;

// ICount starts at 0 every step: block opcodes (LDIR) loop while ICount > 0,
// so a long-running count would turn them into one atomic copy.
HAL_FAST_CODE int z80StepCycles(Z80 &z) {
  const uint8_t op = OpZ80_INL(z.PC.W);
  z.ICount = -Cycles[op];
  StepZ80(&z);

  // EI parks ICount at 1 for RunZ80; undo that
  if (op == OP_EI) {
    z.ICount = -Cycles[op];
  }

  // HALT zeroes ICount and re-executes itself: still costs time
  const int used = -z.ICount;
  return used > MIN_STEP_CYCLES ? used : MIN_STEP_CYCLES;
}
