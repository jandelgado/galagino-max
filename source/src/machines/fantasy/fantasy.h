#ifndef FANTASY_H
#define FANTASY_H

#include "fantasy_logo.h"
#include "fantasy_dipswitches.h"
#include "fantasy_board.h"

// SNK Fantasy: Fantasy board (fantasy_board.h) with a speech board
// played as samples.
class fantasy : public fantasyBoard {
protected:
  // ROM assets, unpacked into the Arena on first data()
  Asset<uint16_t[8], COMPRESSED> fantasy_tiles;
  Asset<unsigned char, COMPRESSED> fantasy_rom;
  Asset<unsigned char, COMPRESSED> fantasy_samples;
  Asset<unsigned char, COMPRESSED> fantasy_sound_rom;
public:
  fantasy();
  uint8_t machineType() override { return MCH_FANTASY; }
  void reset() override;
  static const Logo &logo() { return fantasy_logo; }

private:
  // Snk6502Sound::Host
  const signed char *sample(uint8_t index) override;
  uint32_t sampleLength(uint8_t index) override;
  uint8_t sampleDivider(uint8_t index) override;

  void speechWrite(uint8_t value) override;

  unsigned char speech_cmd = 0, speech_data_bytes = 0;
  unsigned long speech_addr = 0;
};

#endif
