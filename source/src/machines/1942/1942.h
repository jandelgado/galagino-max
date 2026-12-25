#ifndef _1942_H
#define _1942_H

#include "1942_arena_plan.h"
#include "1942_rom1.h"
#include "1942_rom2.h"
#include "1942_rom1_b0.h"
#include "1942_rom1_b1.h"
#include "1942_rom1_b2.h"
#include "1942_dipswitches.h"
#include "1942_logo.h"
#include "1942_character_cmap.h"
#include "1942_spritemap.h"
#include "1942_tilemap.h"
#include "1942_charmap.h"
#include "1942_sprite_cmap.h"
#include "1942_tile_cmap.h"
#include "../tileaddr.h"
#include "../mappedZ80.h"
#include "../../emulation/ay8910.h"
#include "../../emulation/blit.h"
#include "../../emulation/seqlock.h"

class _1942 : public mappedZ80
{
protected:
  // ROM assets, unpacked into the Arena on first data()
  _1942_charmap_asset _1942_charmap;
  // rom_cpu1, b1, b2 compress worst: flash, the Arena holds the tilemap
  _1942_rom_cpu1_asset _1942_rom_cpu1;
  _1942_rom_cpu1_b0_asset _1942_rom_cpu1_b0;
  _1942_rom_cpu1_b1_asset _1942_rom_cpu1_b1;
  _1942_rom_cpu1_b2_asset _1942_rom_cpu1_b2;
  _1942_rom_cpu2_asset _1942_rom_cpu2;
  _1942_sprites_asset _1942_sprites;
  _1942_colormap_tiles_asset _1942_colormap_tiles;
  _1942_tilemap_asset _1942_tilemap;
public:
	_1942();

	uint8_t machineType() override { return MCH_1942; }
	bool useRowBlend() override { return true; }
	void renderAudio(int16_t *out, int n) override { Ay8910::renderBank(ay, out, n); }
	void reset(void) override;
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

private:
	void drawBg(const blit::Strip &strip);
	void drawBgRow(const blit::Strip &strip, int trow, int y);
	void drawChar(const blit::Strip &strip, int col);
	void drawSprite(const blit::Strip &strip, const sprite_S &spr);
	// Cached: hot path reads these per access; data() checks the cache on every call.
	const unsigned char *rom_cpu1_ptr = nullptr;
	const unsigned char *rom_cpu2_ptr = nullptr;
	const unsigned char *rom_cpu1_b0_ptr = nullptr;
	const unsigned char *rom_cpu1_b1_ptr = nullptr;
	const unsigned char *rom_cpu1_b2_ptr = nullptr;
	Z80Map maps[2];  // main, audio CPU

	void mapBank();

	unsigned char _1942_bank = 0;
	unsigned char _1942_palette = 0;
	unsigned short _1942_scroll = 0;
	unsigned char _1942_sound_latch = 0;
	unsigned char _1942_ay_addr[2];
	char sub_cpu_reset = 1;

	unsigned char last_coin = 0;

	static constexpr uint16_t SPRITE_RAM = 0x2400;      // CPU 0xcc00
	static constexpr uint16_t SPRITE_RAM_SIZE = 0x80;

	// Sprites and bg scroll/palette as of the main CPU's vblank IRQ (RST 10h),
	// handed to the video core via Seqlock (see seqlock.h).
	// prepare_frame()/render read video.*, never live RAM/registers. bg tile
	// RAM stays live: the 512-line plane has 256 hidden lines, so freshly
	// streamed rows are never exposed.
	struct VideoState {
		unsigned char sprite_ram[SPRITE_RAM_SIZE];
		uint16_t scroll;
		uint8_t palette;
	};
	Seqlock<VideoState> vblank;
	VideoState video = {};

private:
  static const uint32_t AY_CLOCK = 1500000;
  static const uint8_t AY_GAIN = 5;
  Ay8910 ay[2] = {Ay8910(AY_CLOCK, AY_GAIN), Ay8910(AY_CLOCK, AY_GAIN)};
};

#endif
