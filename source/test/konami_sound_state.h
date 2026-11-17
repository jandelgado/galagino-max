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

// Opcode fetches of the sound CPU at the heads of its idle loops. A parked
// loop runs a few passes per frame (loop entry, IRQ, frame end), a stepped
// one hundreds. Test glue: set idleSound at boot, count in OpZ80_INL.
static const KonamiSound *idleSound = nullptr;
static uint32_t idleFetches = 0;

static void countIdleFetch(uint16_t a) {
  if (!idleSound) {
    return;
  }
  for (const KonamiSound::IdleLoop &l : idleSound->idle) {
    idleFetches += l.pc && a == l.pc;
  }
}

// The loop pcs are right (fetched at all) and the loops park: parked
// 5-145 fetches per frame, stepped 470-1190 (2026-11-17).
static void checkIdleFetches(const char *name, int frames) {
  static const uint32_t MAX_PER_FRAME = 200;
  printf("%s: %u idle fetches per 100 frames\n", name, (unsigned)(idleFetches * 100 / frames));
  TEST_ASSERT_GREATER_THAN(0, idleFetches);
  TEST_ASSERT_LESS_THAN(frames * MAX_PER_FRAME, idleFetches);
}

// Sound RAM as MAME maps it: `size` bytes at base, mirrored up to end. A
// byte written through each mirror reads back at base.
template <class M>
static void checkRamMirror(M &m, uint16_t base, uint16_t size, uint16_t end) {
  static const uint16_t AT = 5;

  m.selectCpu(1, m.maps[1]);
  for (uint32_t a = base; a <= end; a += size) {
    const uint8_t v = (uint8_t)(a >> 8);
    m.wrZ80(a + AT, v);
    TEST_ASSERT_EQUAL_HEX8(v, m.rdZ80(base + AT));
  }
}

#endif
