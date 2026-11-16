#ifndef NIBBLER_H
#define NIBBLER_H

#include "nibbler_logo.h"
#include "nibbler_dipswitches.h"
#include "../fantasy/fantasy_board.h"

// SNK Nibbler: Fantasy board (fantasy_board.h) without speech.
class nibbler : public fantasyBoard {
protected:
  // ROM assets, unpacked into the Arena on first data()
  Asset<uint16_t[8], COMPRESSED> nibbler_tiles;
  Asset<unsigned char, COMPRESSED> nibbler_rom;
  Asset<unsigned char, COMPRESSED> nibbler_sound_rom;
public:
  nibbler();
  uint8_t machineType() override { return MCH_NIBBLER; }
  static const Logo &logo() { return nibbler_logo; }
};

#endif
