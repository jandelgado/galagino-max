#ifndef Z80_STEP_H
#define Z80_STEP_H

#include "../cpus/z80/Z80.h"

// Executes one Z80 instruction and returns its cycles, for boards whose
// timing runs on cycles (MCR, Konami sound, elevator, ...). StepZ80 only charges
// prefixed opcodes, so the main opcode's cycles come from Tables.h here.
int z80StepCycles(Z80 &z);

// A maskable IRQ may be taken now: IFF1 set and not in the instruction
// after EI (IFF_SHADOW, set by StepZ80). NMI ignores both.
static inline bool z80IrqReady(const Z80 &z) {
  return (z.IFF & (IFF_1 | IFF_SHADOW)) == IFF_1;
}

// Instructions ran without StepZ80 (an idle skip charged a loop pass, a
// routine replaced in C): the instruction after EI is past.
static inline void z80EndShadow(Z80 &z) {
  z.IFF &= ~IFF_SHADOW;
}

#endif
