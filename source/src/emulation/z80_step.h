#ifndef Z80_STEP_H
#define Z80_STEP_H

#include "../cpus/z80/Z80.h"

// Executes one Z80 instruction and returns its cycles, for boards whose
// timing runs on cycles (MCR, Konami sound, elevator, ...). StepZ80 only charges
// prefixed opcodes, so the main opcode's cycles come from Tables.h here.
int z80StepCycles(Z80 &z);

#endif
