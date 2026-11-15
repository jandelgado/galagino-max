#ifndef MRTNT_H
#define MRTNT_H

#include "mrtnt_dipswitches.h"
#include "mrtnt_logo.h"
#include "../tileaddr.h"
#include "../pacman/pacman.h"

class mrtnt : public pacman
{
protected:
  // ROM assets, unpacked into the Arena on first data()
  Asset<unsigned char, COMPRESSED> mrtnt_rom;
  Asset<uint32_t[16], COMPRESSED> mrtnt_sprites;
  Asset<unsigned short[8], COMPRESSED> mrtnt_tilemap;
public:
  mrtnt();

  uint8_t machineType() override { return MCH_MRTNT; }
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
