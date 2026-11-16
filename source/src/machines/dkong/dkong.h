#ifndef DKONG_H
#define DKONG_H

#define DKONG_AUDIO_QUEUE_LEN   16
#define DKONG_AUDIO_QUEUE_MASK (DKONG_AUDIO_QUEUE_LEN-1)

#include "dkong_dipswitches.h"
#include "../tileaddr.h"
#include "../mappedZ80.h"
#include "../../emulation/ima_adpcm.h"

class dkong : public mappedZ80
{
protected:
  // ROM assets, unpacked into the Arena on first data()
  Asset<unsigned short[256][4], COMPRESSED> dkong_colormap;
  Asset<unsigned char, COMPRESSED> dkong_rom_cpu1;
  Asset<unsigned char, COMPRESSED> dkong_rom_cpu2;
  Asset<uint32_t[16], COMPRESSED> dkong_sprites;
  Asset<unsigned short[8], COMPRESSED> dkong_tilemap;
  Asset<unsigned char, COMPRESSED> dkong_samples[6];  // walk0-2, jump, stomp, fall
public:
	dkong();

 	void reset() override;
	void start(void) override;
	void renderAudio(int16_t *out, int n) override;
	uint8_t machineType() override { return MCH_DKONG; }

	void wrI8048_port(struct i8048_state_S *state, unsigned char port, unsigned char pos) override;
	unsigned char rdI8048_port(struct i8048_state_S *state, unsigned char port) override;
	unsigned char rdI8048_xdm(struct i8048_state_S *state, unsigned char addr) override;
	unsigned char rdI8048_rom(struct i8048_state_S *state, unsigned short addr) override;

	void run_frame(void) override;
	void prepare_frame(void) override;
	void render_row(short row) override;
	static const Logo &logo(void);
#ifdef LED_PIN
	static const CRGB MENU_LEDS[NUM_LEDS];
	void gameLeds(CRGB *leds) override;
#endif

	unsigned char dkong_obuf_toggle = 0;
	unsigned char dkong_audio_transfer_buffer[DKONG_AUDIO_QUEUE_LEN][64];
	unsigned char dkong_audio_rptr = 0, dkong_audio_wptr = 0;
	ima_adpcm::Voice dkong_sample[5]; // walk, jump, stomp, (unused), fall

protected:
	unsigned char ioRead(unsigned short Addr) override;
	void ioWrite(unsigned short Addr, unsigned char Value) override;
	void mapBoard(const unsigned char *rom, uint16_t romSize);
	void attachSoundRom(const unsigned char *rom);

 	// virtual: dkongjr draws its own tiles and sprites
 	virtual void blit_tile(short row, char col);
	virtual void blit_sprite(short row, unsigned char s);
	void trigger_sound(char snd);

	Z80Map map;
	
	i8048_state_S cpu_8048;
	
	// sound effects register between 8048 and z80
	unsigned char dkong_sfx_index = 0x00;

	// the audio cpu is a mb8884 which in turn is 8048/49 compatible
	unsigned char dkong_audio_assembly_buffer[64];

	// sound CPU program (0x000-0x7ff) and its MOVX sound tables (0x800-0xfff)
	static const uint16_t SOUND_ROM_SIZE = 0x1000;
	const unsigned char *sound_rom = nullptr;

private:
	// special variables for dkong
	unsigned char colortable_select = 0;

	// Cached: hot path reads these per access; data() checks the cache on every call.
	const unsigned char *rom_cpu1_ptr = nullptr;
};

#endif