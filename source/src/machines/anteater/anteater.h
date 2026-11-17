#ifndef anteater_H
#define anteater_H

#include "anteater_dipswitches.h"
#include "anteater_logo.h"
#include "../tileaddr.h"
#include "../frogger/frogger.h"

class anteater : public frogger
{
protected:
  // ROM assets, unpacked into the Arena on first data()
  Asset<unsigned char, COMPRESSED> anteater_rom_cpu1;
  Asset<unsigned char, COMPRESSED> anteater_rom_cpu2;
  Asset<uint32_t[16], COMPRESSED> anteater_sprites;
  Asset<unsigned short[8], COMPRESSED> anteater_tilemap;
public:
  anteater();

 	void reset() override;
  void start(void) override;

  uint8_t machineType() override { return MCH_ANTEATER; }

  void prepare_frame(void) override;
  void render_row(short row) override;

  static const Logo &logo(void);

#ifdef LED_PIN	
  static const CRGB MENU_LEDS[NUM_LEDS];
  void gameLeds(CRGB *leds) override;
#endif

protected:
  unsigned char ioRead(unsigned short Addr) override;
  void ioWrite(unsigned short Addr, unsigned char Value) override;

private:
  static const unsigned short AUDIO_RAM_OFFSET = 0x0d00;  // of the audio CPU's RAM in `memory`

  unsigned char showCustomBackground = 0;
  unsigned char ignoreFireButton;
};

#endif
