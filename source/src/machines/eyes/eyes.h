#ifndef EYES_H
#define EYES_H

#include "eyes_dipswitches.h"
#include "eyes_logo.h"
#include "../tileaddr.h"
#include "../pacman/pacman.h"

class eyes : public pacman
{
protected:
  // ROM assets, unpacked into the Arena on first data()
  Asset<unsigned char, COMPRESSED> eyes_rom;
  Asset<uint32_t[16], COMPRESSED> eyes_sprites;
  Asset<unsigned short[8], COMPRESSED> eyes_tilemap;
public:
  eyes();

  uint8_t machineType() override { return MCH_EYES; }
  void start(void) override;
  void outZ80(unsigned short Port, unsigned char Value) override;

  void run_frame(void) override;
  static const Logo &logo(void);  

#ifdef LED_PIN
       static const CRGB MENU_LEDS[NUM_LEDS];
       void gameLeds(CRGB *leds) override;
#endif
  
protected:
  unsigned char ioRead(unsigned short Addr) override;
  void ioWrite(unsigned short Addr, unsigned char Value) override;

  const unsigned short *tileRom(unsigned short addr) override;
  const unsigned short *colorRom(unsigned short addr) override;
  const uint32_t *spriteRom(unsigned char code) override;
};

#endif
