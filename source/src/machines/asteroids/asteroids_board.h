#ifndef ASTEROIDS_BOARD_H
#define ASTEROIDS_BOARD_H

#include "../dvgMachine.h"
#include "asteroids_sound.h"

// Atari Asteroids board, MAME atari/asteroid.cpp: Asteroids (asteroids.h)
// and Asteroids Deluxe (machines/astdelux) derive from it.
// One M6502 at 12.096 MHz / 8, DVG vector display 1024x768, ROT0. The
// picture stays upright, scaled to the panel width and centered vertically:
//
//   native (landscape)            panel (portrait, 240 x 288)
//   y 906 +-----------+           +-----------------+ row 0
//         |           |           +-----------------+ row 51  = y 906
//         |           |    ->     |    185 high     |
//   y 118 +-----------+           +-----------------+ row 235 = y 118
//         x 0      x 1023         +-----------------+ row 287
//                                 col 0 = x 0, col 239 = x 1023
//
// Native HDMI: the same area on 622 x 480.
//
// A game owns its ROM assets: its ctor passes them to attach().
class asteroidsBoard : public dvgMachine {
public:
  void reset() override;

protected:
  struct Game {
    uint16_t vrom, vrom_size, rom; // CPU addresses; rom ends at 0x7fff
    uint16_t players;              // RAM: players in the current game, 0 in attract
    uint8_t dsw;
    uint8_t sound_regs;            // index of AST_SND_* in soundregs
    // buttons of the hyperspace / shields input in game, and outside of it,
    // where it confirms the letters of the high score initials
    unsigned int action_keys, initials_keys;
  };

  explicit asteroidsBoard(const Game &game);
  void attach(const unsigned char *rom, const unsigned char *vrom);

  // I/O the board does not handle
  virtual uint8_t gameRead(uint16_t a) { return 0; }
  virtual void gameWrite(uint16_t a, uint8_t v) {}
  // after a write to the audio latch
  virtual void latchWritten(uint8_t latch) {}

  void setRamsel(bool on); // swap player RAM pages 2 and 3
  bool in_game() const;
#ifdef LED_PIN
  void explosionLeds(CRGB *leds, const CRGB *idle, const CRGB &flash) const;
#endif

private:
  void mapMemory();
  void mapPlayerRam();
  static uint8_t main_read(m6502_t *, uint16_t);
  static void main_write(m6502_t *, uint16_t, uint8_t);
  uint8_t in0(uint8_t bit) const;
  uint8_t in1(uint8_t bit) const;
  uint16_t map_lines(uint16_t count) override;

  const Game game;
  const unsigned char *rom = nullptr, *vrom = nullptr;
  bool ramsel = false;
};

#endif
