#ifndef KONAMI_SOUND_STATE_H
#define KONAMI_SOUND_STATE_H

#include <stdint.h>
#include <string.h>

// The AY registers in the layout the machines kept in machineBase::soundregs
// before KonamiSound, so state hashes recorded then still compare: every
// register written (frogger, anteater) or the sound registers R0-R13 only
// (scramble, time pilot families). Needs KonamiSound's privates public.
enum PortRegs { WITH_PORTS, WITHOUT_PORTS };

template <int N>
static void oldSoundregs(const KonamiSound &sound, uint8_t (&out)[N], PortRegs ports) {
  static const int PORT_A = 14;
  static_assert(N >= KonamiSound::AY_REGS, "soundregs holds both chips");

  memset(out, 0, N);
  memcpy(out, sound.regs, KonamiSound::AY_REGS);
  if (ports == WITH_PORTS) {
    return;
  }
  for (int c = 0; c < KonamiSound::MAX_AYS; c++) {
    memset(out + c * Ay8910::REG_COUNT + PORT_A, 0, Ay8910::REG_COUNT - PORT_A);
  }
}

#endif
