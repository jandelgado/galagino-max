#ifndef POLEPOS_CUSTOMS_H
#define POLEPOS_CUSTOMS_H

#include <stdint.h>

// Pole Position's Namco custom chips behind the 06xx, as protocol models
// (no MCU programs), ported from QUALIFIER core/polepos.c (aedile, 0BSD)
// after MAME's pre-MCU namco51 / namco53 drivers:
//
//   Z80 9000 data / 9100 ctrl
//        |
//      06xx --cs0--> 51xx  coins, credits, IN0 + DSWB
//           --cs1--> 53xx  steering position, DSWA
//           --cs2--> 52xx  sample number   } bytes go to the sound board
//           --cs3--> 54xx  noise           } (machine: writes52 / writes54)
//
// The 06xx raises the Z80 NMI every 2^n of its clocks (ctrl b7-5, 0 stops
// it, MAME namco06.cpp); the game moves one byte per NMI.

struct PoleposInput {
  uint8_t steer = 0;   // wheel position, free running, wraps; the game reads deltas
  uint8_t accel = 0;   // 0..0x90
  uint8_t brake = 0;   // 0..0x90
  bool gear = false;   // high gear
  bool coin = false;
};

// Galagino buttons to the cabinet: left / right turn the wheel, FIRE is
// the gas pedal, down (or B on the galagino controller) the brake, each
// press of up shifts between low and high gear (a lever: it stays), EXTRA
// the coin. The game has no start button: a coin starts the race.
struct PoleposControls {
  uint8_t wheel = 0;
  bool high = false;
  bool upHeld = false;   // gear shifts on the press only
};
static const uint8_t ACCEL_FULL = 0x90;   // MAME pedal maximum
static const uint8_t STEER_STEP = 1;      // wheel counts per frame while held (MAME keydelta 4 x sensitivity 30 %)

PoleposInput poleposMapInput(uint32_t buttons, PoleposControls &state);

class PoleposCustoms {
public:
  // Z80 cycles per 06xx clock (MASTER_CLOCK / 8 / 64 = 48 kHz)
  static const int32_t N06_TICK = 64;

  void reset();      // board reset
  void resetIo();    // latch bit 1 (IOSEL) low: 51xx and 53xx restart

  uint8_t dataRead();
  void dataWrite(uint8_t v);
  uint8_t ctrlRead() const { return ctrl; }
  void ctrlWrite(uint8_t v);

  // advances the NMI timer by Z80 cycles; true when the Z80 NMI fires
  bool nmiDue(int32_t cycles) {
    if (nmiCountdown < 0) {
      return false;
    }
    nmiCountdown -= cycles;
    if (nmiCountdown >= 0) {
      return false;
    }
    nmiCountdown += nmiPeriod;
    return true;
  }

  // cycles until the next NMI, at most limit
  int32_t cyclesToNmi(int32_t limit) const {
    return nmiCountdown < 0 || nmiCountdown >= limit ? limit : nmiCountdown + 1;
  }

  // IN0 as the 51xx sees it; sb0: latch bit 6 (start lamp / auto start)
  uint8_t in0() const;

  PoleposInput in;
  uint8_t dswa = 0, dswb = 0;
  bool sb0 = false;

  // a data write also goes to the 52xx / 54xx
  bool writes52() const { return !(ctrl & CTRL_READ) && (ctrl & CS_52); }
  bool writes54() const { return !(ctrl & CTRL_READ) && (ctrl & CS_54); }

private:
  static const uint8_t CTRL_READ = 0x10;
  static const uint8_t CS_51 = 0x01, CS_53 = 0x02, CS_52 = 0x04, CS_54 = 0x08;

  uint8_t n51Read();
  void n51Write(uint8_t v);
  uint8_t n53Read();

  uint8_t ctrl = 0;
  int32_t nmiCountdown = -1;   // -1: timer stopped
  int32_t nmiPeriod = N06_TICK;

  struct N51 {
    enum Mode : uint8_t { SWITCH, CREDIT, PLAYING };
    Mode mode;
    uint8_t inCount;
    uint8_t credits;
    uint8_t coins[2];
    uint8_t coinsPerCredit[2];
    uint8_t creditsPerCoin[2];
    uint8_t coinCreditBytes;   // coinage bytes still to come after command 1
    bool remapJoy;
    uint8_t lastCoins;
    uint8_t lastButtons;
  } n51;

  uint8_t n53Count = 0;
};

#endif
