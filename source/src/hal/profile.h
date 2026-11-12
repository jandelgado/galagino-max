#ifndef HAL_PROFILE_H
#define HAL_PROFILE_H

#include <stdint.h>

// PC sampling for DEBUG_PROFILE builds: a timer interrupt on each core
// reports where it interrupted that core. ESP only so far.
//
//   core 0 timer IRQ --+
//                      +--> sample(core, pc, idle)   (interrupt context)
//   core 1 timer IRQ --+
namespace hal {

// pc: the interrupted instruction; idle: the core ran its idle task.
// Called in interrupt context: no blocking, no printf.
typedef void (*ProfileSample)(int core, uint32_t pc, bool idle);

// Sets the timers up, once, at boot: a running game may have no heap left
// for it (gyruss). About `hz` samples per second and core, off the 60 Hz
// frame rhythm. False if a timer could not be set up.
bool profileInit(uint32_t hz, ProfileSample sample);

// Samples arrive while it runs. After profileRun(false) at most the sample
// in flight on the other core still lands.
void profileRun(bool run);

// first address of the platform's code (flash, RAM code and ROM lie in the
// 4 MB above it)
#if defined(HAL_ESP)
static const uint32_t PROFILE_CODE_BASE = 0x40000000;
#endif

} // namespace hal

#endif // HAL_PROFILE_H
