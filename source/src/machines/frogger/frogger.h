#ifndef FROGGER_H
#define FROGGER_H

#include "frogger_dipswitches.h"
#include "../galaxianboard/galaxian_board.h"
#include "../konami/konami_sound.h"

class frogger : public galaxianBoard
{
protected:
  // ROM assets, unpacked into the Arena on first data()
  Asset<unsigned char, COMPRESSED> frogger_rom_cpu1;
  Asset<unsigned char, COMPRESSED> frogger_rom_cpu2;
  Asset<uint32_t[16], COMPRESSED> frogger_sprites;
  Asset<unsigned short[8], COMPRESSED> frogger_tilemap;
  // a subclass on its own sound board (anteater)
  frogger(const KonamiSound::Layout &soundLayout, const KonamiSound::IdleLoops &soundIdle);
public:
	frogger();

	uint8_t machineType() override { return MCH_FROGGER; }
	void renderAudio(int16_t *out, int n) override { sound.render(out, n); }
	void start(void) override;
	void outZ80(unsigned short Port, unsigned char Value) override;
	unsigned char inZ80(unsigned short Port) override;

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
	Z80Map maps[2];  // main, audio CPU
	KonamiSound sound;
};

#endif