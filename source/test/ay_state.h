#ifndef AY_STATE_H
#define AY_STATE_H

#include <stdint.h>
#include <string.h>

// The AY registers in the layout the machines kept in machineBase::soundregs
// before Ay8910 owned them, so state hashes recorded then still compare:
// every register written or the sound registers R0-R13 only.
enum PortRegs { WITH_PORTS, WITHOUT_PORTS };

static const int SOUNDREGS_SIZE = 80;

template <int CHIPS>
static void aySoundregs(const Ay8910 (&ay)[CHIPS], uint8_t (&out)[SOUNDREGS_SIZE], PortRegs ports) {
  static const int PORT_A = 14;
  static_assert(CHIPS * Ay8910::REG_COUNT <= SOUNDREGS_SIZE, "soundregs holds all chips");

  memset(out, 0, sizeof(out));
  const int regs = ports == WITH_PORTS ? Ay8910::REG_COUNT : PORT_A;
  for (int c = 0; c < CHIPS; c++) {
    for (int r = 0; r < regs; r++) {
      out[c * Ay8910::REG_COUNT + r] = ay[c].read(r);
    }
  }
}

#endif
