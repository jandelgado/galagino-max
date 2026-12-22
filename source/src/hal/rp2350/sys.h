#ifndef HAL_RP2350_SYS_H
#define HAL_RP2350_SYS_H

#include <stdint.h>

namespace hal {

struct SysInfo {
  const char *chip;
  uint32_t revision;
  uint32_t cores;
  uint32_t cpuMhz;
  uint32_t flashBytes;
  const char *sdkVersion;
};

struct MemInfo {
  uint32_t free;
  uint32_t largest;   // largest free block (not tracked: equals free)
  uint32_t minFree;   // lowest free since boot (not tracked: equals free)
};

void sysInfo(SysInfo &out);

// The malloc heap: one region on this chip, so both report the same.
MemInfo memInfo();
MemInfo memInfoData();
void memDump();

// One RAM region on this chip: plain malloc.
void *allocSpare(uint32_t bytes);

// Console (USB serial) ready for printf; waits up to 2 s for a host.
void consoleInit();

// Bytes typed into the console, at most len, 0 when none: never blocks.
// Video core only (USB).
int consoleRead(char *buf, int len);

void printPlatformInfo();

// Not supported: supported is set to false.
bool imageVerify(bool &supported);

uint32_t random32();

// Crash record: stored before the reset, printed by printPlatformInfo().
static const uint32_t CRASH_STACK = 1;  // a = first two letters of the task name
static const uint32_t CRASH_FAULT = 2;  // a = pc, b = lr
static const uint32_t CRASH_PANIC = 3;  // a = caller of panic(), b = its message
[[noreturn]] void crashReboot(uint32_t kind, uint32_t a, uint32_t b);

// Machine type whose code is in the overlay area, part of the record: a pc
// there belongs to that game.
void crashNoteGame(uint8_t machineType);

// The last reset was a watchdog reset.
bool resetWasPanic();

} // namespace hal

#endif // HAL_RP2350_SYS_H
