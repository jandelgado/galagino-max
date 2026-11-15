#ifndef crush_H
#define crush_H

#include "crush_dipswitches.h"
#include "crush_logo.h"
#include "../tileaddr.h"
#include "../pacman/pacman.h"

class crush : public pacman
{
protected:
  // ROM assets, unpacked into the Arena on first data()
  Asset<unsigned char, COMPRESSED> crush_rom;
  Asset<uint32_t[16], COMPRESSED> crush_sprites;
  Asset<unsigned short[8], COMPRESSED> crush_tilemap;
public:
  crush();

  uint8_t machineType() override { return MCH_CRUSH; }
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

private:
  void maketrax_protection_w(uint8_t data);
  uint8_t maketrax_special_port2_r(unsigned short offset);
  uint8_t maketrax_special_port3_r(unsigned short offset);
  uint8_t m_maketrax_counter;
  uint8_t m_maketrax_offset;
  uint8_t m_maketrax_disable_protection;
  unsigned long timerSoundChanged;
};



#endif
