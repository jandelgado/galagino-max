#ifndef BOSCONIAN_H
#define BOSCONIAN_H

#include "bosconian_logo.h"
#include "bosconian_arena_plan.h"
#include "../mappedZ80.h"
#include "../../emulation/namco06.h"
#include "../../emulation/namco50.h"
#include "../../emulation/namco51.h"

// Bosconian (Namco 1981), MAME namco/galaga.cpp (bosco_state), video
// namco/bosco.cpp. Galaga board family:
//
//   3x Z80 3.072 MHz, one memory map, own ROM at 0000-3fff each
//     main: 06xx_0 (7000 data / 7100 ctrl) -> 51xx (cs0, coins + stick),
//           50xx_1 (cs2, score), 54xx (cs3, noise); NMI from the 06xx
//     sub:  06xx_1 (9000 / 9100) -> 50xx_2 (cs0), 52xx (cs1, speech)
//     sub2: NMI at lines 64 and 192 while enabled
//   7800-7fff shared RAM, 8000-8fff video RAM (tiles, radar, sprites)
//   6800-6807 DIP read, 6800-681f WSG, 6820-6827 latch, 9800-9877 video regs
//   264 lines of 192 cycles; vblank IRQ (line 240) to main and sub, held
//   until the CPU clears its latch bit. CPUs interleaved every 4 lines.
//
// ROT0, native 288 x 224: playfield cropped, radar kept (render).
class bosconian : public mappedZ80 {
private:
  bosconian_rom_cpu1_asset bosconian_rom_cpu1;
  bosconian_rom_cpu2_asset bosconian_rom_cpu2;
  bosconian_rom_cpu3_asset bosconian_rom_cpu3;
  bosconian_50xx_asset bosconian_50xx;

public:
  bosconian();
  uint8_t machineType() override { return MCH_BOSCONIAN; }
  void reset() override;
  void start() override;
  void run_frame() override;
  void prepare_frame() override;
  void render_row(short row) override;
  static const Logo &logo() { return bosconian_logo; }
#ifdef LED_PIN
  static const CRGB MENU_LEDS[NUM_LEDS];
#endif

  // memory[] layout
  static const uint16_t SHARE_OFS = 0x0000;   // 7800-7fff
  static const uint16_t VRAM_OFS = 0x0800;    // 8000-8fff
  static const uint16_t RAM_END = 0x1800;
  static_assert(RAM_END <= RAMSIZE, "bosconian RAM exceeds memory[]");

protected:
  unsigned char ioRead(unsigned short Addr) override;
  void ioWrite(unsigned short Addr, unsigned char Value) override;

private:
  static const uint8_t CPUS = 3;
  static const uint8_t BUSES = 2;   // 06xx_0 on main, 06xx_1 on sub

  Z80Map maps[CPUS];
  int32_t debt[CPUS] = {};          // cycles run past the last slice
  bool irqLine[2] = {};             // vblank IRQ held, main / sub
  bool subsRunning = false;         // latch b3: sub, sub2, 50xx_1, 51xx, 54xx out of reset
  bool sub2Nmi = false;             // latch b2 low: sub2 NMI enabled
  uint16_t scanline = 0;

  Namco06Timer n06[BUSES] = {Namco06Timer(64), Namco06Timer(512)};
  uint8_t ctrl06[BUSES] = {};
  uint32_t busCycle[BUSES] = {};    // CPU cycles since power on, 06xx clock phase
  Namco50 n50[BUSES];               // 50xx_1 on main, 50xx_2 on sub
  Namco51 n51;

  void runCpu(uint8_t c, int32_t cycles);
  void bus(uint8_t b, int32_t cycles, Z80 &z);
  uint8_t busRead(uint8_t b);
  void busWrite(uint8_t b, uint8_t v);
  void busCtrl(uint8_t b, uint8_t v);
  void latchWrite(uint8_t bit, bool on);
  void ports51(uint8_t port[4]) const;
};

#endif
