#ifndef BAGMAN_H
#define BAGMAN_H

#include "bagman_dipswitches.h"
#include "bagman_logo.h"

#include "../tileaddr.h"
#include "../mappedZ80.h"
#include "bagman_sound.h"

class bagman : public mappedZ80
{
protected:
  // ROM assets, unpacked into the Arena on first data()
  Asset<unsigned char, COMPRESSED> bagman_rom_cpu;
  Asset<uint32_t[16], COMPRESSED> bagman_sprites;
  Asset<unsigned short[8], COMPRESSED> bagman_tilemap;
public:
  bagman();

  uint8_t machineType() override { return MCH_BAGMAN; }
  void renderAudio(int16_t *out, int n) override { sound.render(soundregs, out, n); }
  void start(void) override;
  
  void run_frame(void) override;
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

  void blit_tile(short row, char col) override;
  void blit_sprite(short row, unsigned char s) override;
  virtual const unsigned short *tileRom(unsigned short addr);
  virtual const unsigned short *colorRom(unsigned short addr);
  virtual const uint32_t *spriteRom(unsigned char code);
  
private:
  void pitch_w(uint8_t data);
  unsigned char gfxbank;
  Z80Map map;

private:
  BagmanSound sound;
};

#endif
