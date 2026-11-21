#ifndef NAMCO51_H
#define NAMCO51_H

#include <stdint.h>

// Namco 51xx I/O chip (coins, credits, sticks, buttons), the pre-MCU model
// of MAME namco/namco51.cpp. The CPU talks to it through a 06xx: write()
// takes command bytes, read() returns the next byte of the current mode.
//
//   port[0], port[1]: player 1 / 2 stick (low nibble, active low)
//   port[2]: b0 P1 button, b1 P2 button, b2 start 1, b3 start 2
//   port[3]: b0 coin 1, b1 coin 2, b2 service coin, b3 test
//
// The board wires its inputs to these four ports (MAME input_callback<0-3>).
// Switch mode: the raw ports. Credit mode: BCD credits (coins counted by
// the chip, a start press takes them), then per player stick | button
// edge << 4 | button level << 5, all active low.
class Namco51 {
public:
  void reset();

  // a 06xx read session starts at the mode's first byte
  void startRead() { inCount = 0; }

  void write(uint8_t v);
  uint8_t read(const uint8_t port[4]);

private:
  enum Mode : uint8_t { SWITCH, CREDIT, PLAYING };

  uint8_t readCredits(const uint8_t port[4]);
  uint8_t readStick(uint8_t player, const uint8_t port[4]);

  Mode mode = SWITCH;
  uint8_t inCount = 0;
  uint8_t credits = 0;
  uint8_t coins[2] = {};
  uint8_t coinsPerCredit[2] = {};
  uint8_t creditsPerCoin[2] = {};
  uint8_t coinCreditBytes = 0;   // coinage bytes still to come after command 1
  bool remapJoy = false;
  uint8_t lastCoins = 0;
  uint8_t lastButtons = 0;
};

#endif
