#ifndef BUBBLES_BOARD_H
#define BUBBLES_BOARD_H

#include "b1_board.h"

// Bubbles: 8-way stick on IN0, no button; 8 bit CMOS
class BubblesBoard : public B1Board {
public:
  BubblesBoard(Ram *ram, uint8_t *scanA, uint8_t *scanB, const uint8_t *rom,
               const uint8_t *soundRom)
    : B1Board(config(), ram, scanA, scanB, rom, soundRom) {}

protected:
  uint8_t in0() override {
    const unsigned int k = keys();
    return ((k & BOARD_KEY_UP) ? UP : 0) | ((k & BOARD_KEY_DOWN) ? DOWN : 0) |
           ((k & BOARD_KEY_LEFT) ? LEFT : 0) | ((k & BOARD_KEY_RIGHT) ? RIGHT : 0) |
           ((k & BOARD_KEY_START) ? START1 : 0);
  }
  uint8_t in1() override { return 0; }

private:
  static const uint8_t UP = 0x01, DOWN = 0x02, LEFT = 0x04, RIGHT = 0x08, START1 = 0x20;
  // MAME: the restore prompt shows from frame 640 on; its loop (0xd3fa) takes
  // Advance and starts the game, which enters the test menu if it is still held
  static const uint16_t ADVANCE_FRAME = 750;
  static const uint8_t ADVANCE_FRAMES = 4;

  static const BoardConfig &config() {
    static const BoardConfig cfg = { 3, 0, 0x3ff, 0xf000, ADVANCE_FRAME, ADVANCE_FRAMES, 0, 1 };
    return cfg;
  }
};

#endif
