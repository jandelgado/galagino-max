#include <stdio.h>
#include "../hal/hal.h"
#include "emulation.h"
#include "input.h"
#include "../machines/mappedZ80.h"

// A hung emulation task panics after this many seconds without a frame.
static const uint32_t EMULATION_WDT_TIMEOUT_S = 8;

// including of "../machines/machineBase.h" in "emulation.h" not possible
extern machineBase *currentMachine;
extern Input input;
static hal::TaskHandle emulationTaskHandle;
static hal::Signal frameSignal;  // video core -> emulation core: next frame
volatile static char doDeleteEmulationTask;
volatile static bool taskRunning;
static FrameStats frameStats;

#if defined(DEBUG_TIMING) || defined(DEBUG_TIMING_FPS_HUD)
#define EMULATION_MEASURE_FPS
static uint32_t counter;
static uint32_t timeTotal = 0;
static uint32_t cpuStart;
static uint32_t cpuSum = 0;     // microseconds
static uint32_t cpuMax = 0;
static uint32_t videoSum = 0;
#endif

#ifdef DEBUG_TIMING_FPS_HUD
volatile uint16_t emulation_fps;
// HUD rate over the last 6 of the 10-frame windows (1 s): frame starts
// jitter by the 1 ms sleep tick, +-0.5 Hz over one window, the integer
// flickered 59 / 60 / 61
static const uint8_t HUD_WINDOWS = 6;
static const uint32_t WINDOW_FRAMES = 10;
static uint32_t hudStarts[HUD_WINDOWS];  // window starts, oldest at hudSlot
static uint8_t hudSlot;
static uint8_t hudWindows;               // windows since the machine start, up to 6

// at a window start: rounded Hz since the oldest window start
static void hudUpdate(uint32_t now) {
  if (counter == 0) {
    for (uint8_t i = 0; i < HUD_WINDOWS; i++) {
      hudStarts[i] = now;
    }
    hudWindows = 0;
    return;
  }

  if (hudWindows < HUD_WINDOWS) {
    hudWindows++;
  }
  const uint32_t us = now - hudStarts[hudSlot];
  const uint32_t frames = hudWindows * WINDOW_FRAMES;
  emulation_fps = us ? (frames * 1000000 + us / 2) / us : 0;
  hudStarts[hudSlot] = now;
  hudSlot = (hudSlot + 1) % HUD_WINDOWS;
}
#endif

void emulation_start() {
#ifdef EMULATION_MEASURE_FPS
  timeTotal = hal::micros();
  counter = 0;
#endif
  currentMachine->reset();
  currentMachine->start();
  frameSignal.clear();  // a frame signalled for the previous machine is stale
  emulationTaskHandle = hal::taskSpawn(emulation_task, NULL, "emulation task", 4096, 2, hal::EMULATION_CORE);
  taskRunning = true;
  hal::watchdogWatch(emulationTaskHandle, EMULATION_WDT_TIMEOUT_S);
}

void emulation_stop() {
  if (!emulationTaskHandle)
    return;

  input.disable(); // disable input read from nunchuck
  doDeleteEmulationTask = 1;
  while (doDeleteEmulationTask) {
    frameSignal.give();
    hal::sleepMs(1);
  }

  taskRunning = false;
  emulationTaskHandle = NULL;
  currentMachine->reset();  // clear sound output

  input.enable(); // enable input read from nunchuck
}

void emulation_notifyGive() {
  if (!emulationTaskHandle)
    return;

  frameSignal.give();
}

FrameStats &emulation_frameStats() {
  return frameStats;
}

bool emulation_taskRunning() {
  return taskRunning;
}

void emulation_videoRendered(void) {
#ifdef EMULATION_MEASURE_FPS
  videoSum += hal::micros() - cpuStart;
#endif
}

HAL_FAST_CODE void emulation_task(void *p) {  
  currentMachine->start();

  for(;;) {
#ifdef EMULATION_MEASURE_FPS
    cpuStart = hal::micros();
#endif

    const uint32_t frameStart = hal::micros();
    currentMachine->run_frame();
    // boot runs unpaced (see below): its frames have no deadline
    if (currentMachine->game_started) {
      frameStats.add(hal::micros() - frameStart);
    }
    hal::watchdogFeed();

    if (doDeleteEmulationTask) {
      doDeleteEmulationTask = 0;
      hal::watchdogUnwatch(emulationTaskHandle);
      hal::taskExit();
    }

#ifdef EMULATION_MEASURE_FPS
    const uint32_t cpuUs = hal::micros() - cpuStart;
    cpuSum += cpuUs;
    if (cpuUs > cpuMax) cpuMax = cpuUs;

    // The 60hz vblank rate is in turn 16.6 ms.
  if (counter % 10 == 0) {
    // good time total: 160...170ms
    uint32_t now = cpuStart;
    uint32_t dt = (now - timeTotal) / 1000;  // ms
#ifdef DEBUG_TIMING_FPS_HUD
    hudUpdate(now);
#endif
#ifdef DEBUG_TIMING
    uint32_t hz = now != timeTotal ? 10000000 / (now - timeTotal) : 0;
    printf("10-frames: %3u Hz | Total: %3u ms | Cpu: %3u ms | Max: %5u us | Video: %3u ms\n", hz, dt,
           (cpuSum + 500) / 1000, cpuMax, (videoSum + 500) / 1000);
#endif
    timeTotal = now;
    cpuSum = 0;
    cpuMax = 0;
    videoSum = 0;
  }
  counter++;
#endif
   
  // Wait for signal from video task to emulate a 60Hz frame rate. Don't do
  // this unless the game has actually started to speed up the boot process
  // a little bit.
  if(currentMachine->game_started)
    frameSignal.take(hal::WAIT_FOREVER);
  else
    hal::sleepMs(1); // give a millisecond delay to make the watchdog happy
  }
}

// The Z80 core's memory access, once per opcode byte and operand: in IRAM
// for every game. Every Z80 machine is a mappedZ80: the page lookup runs
// here, the machine is called only for unmapped pages.
HAL_FAST_CODE unsigned char OpZ80_INL(unsigned short Addr) {
  return mappedZ80::fetch(Addr);
}

HAL_FAST_CODE unsigned char OpPrefixZ80_INL(unsigned short Addr) {
  return currentMachine->opPrefixZ80(Addr);
}

void OutZ80(unsigned short Port, unsigned char Value) {
  currentMachine->outZ80(Port, Value);
}
  
unsigned char InZ80(unsigned short Port) {
  return currentMachine->inZ80(Port);
}

HAL_FAST_CODE void WrZ80(unsigned short Addr, unsigned char Value) {
  mappedZ80::write(Addr, Value);
}

HAL_FAST_CODE unsigned char RdZ80(unsigned short Addr) {
  return mappedZ80::read(Addr);
}

void PatchZ80(Z80 *R) {
}

void i8048_port_write(i8048_state_S *state, unsigned char port, unsigned char pos) {
  currentMachine->wrI8048_port(state, port, pos);
}

unsigned char i8048_port_read(i8048_state_S *state, unsigned char port) {
  return currentMachine->rdI8048_port(state, port);
}

unsigned char i8048_rom_read(i8048_state_S *state, unsigned short addr) {
  return currentMachine->rdI8048_rom(state, addr);
}

unsigned char i8048_xdm_read(i8048_state_S *state, unsigned char addr) {
  return currentMachine->rdI8048_xdm(state, addr);
}

void i8048_xdm_write(i8048_state_S *state, unsigned char addr, unsigned char data) {
  currentMachine->wrI8048_xdm(state, addr, data);
}

unsigned char HAL_HOT_CODE m6809_read(m6809_state *s, uint16_t addr) {
  return currentMachine->m6809_read(s, addr);
}

void HAL_HOT_CODE m6809_write(m6809_state *s, uint16_t addr, uint8_t val) {
  currentMachine->m6809_write(s, addr, val);
}

unsigned char HAL_HOT_CODE m6809_read_opcode(m6809_state *s, uint16_t addr) {
  return currentMachine->m6809_read_opcode(s, addr);
}
