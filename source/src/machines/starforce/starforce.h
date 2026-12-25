#ifndef STARFORCE_H
#define STARFORCE_H

#include "../tileaddr.h"
#include "../mappedZ80.h"
#include "../../emulation/any_asset.h"
#include "starforce_arena_plan.h"
#include "../../emulation/sn76489.h"
#include "../../emulation/seqlock.h"

// Offsets
#define STARFORCE_GENERAL_RAM   	0x0000	//1000
#define STARFORCE_FG_VIDEO_RAM  	0x1000	//400
#define STARFORCE_FG_COLOR_RAM  	0x1400	//400
#define STARFORCE_SPRITE_RAM  		0x1800	//80
#define STARFORCE_PALETTE_RAM  		0x1880	//200
#define STARFORCE_HW_CONTROL_RAM  	0x1A80	//40
#define STARFORCE_BG3_VIDEO_RAM  	0x1AC0	//800
#define STARFORCE_BG2_VIDEO_RAM  	0x22C0	//800
#define STARFORCE_BG1_VIDEO_RAM  	0x2AC0	//800
#define STARFORCE_RADAR_RAM  		0x32C0	//400
#define STARFORCE_SOUND_RAM  		0x36C0	//400

class starforce : public mappedZ80
{
public:
	starforce();

	uint8_t machineType() override { return MCH_STARFORCE; }
	bool useRowBlend() override { return true; }
	void renderAudio(int16_t *out, int n) override { Sn76489::renderBank(sn, out, n); }
	signed char useVideoHalfRate() override { return 1; }

	void start() override;
	unsigned char inZ80(unsigned short Port) override; 
	void outZ80(unsigned short Port, unsigned char Value) override;

	void run_frame(void) override;
	void prepare_frame(void) override;
	void render_row(short row) override;
	static const Logo &logo(void);

#ifdef LED_PIN
	static const CRGB MENU_LEDS[NUM_LEDS];
	void gameLeds(CRGB *leds) override;
#endif

protected:
	// ROM assets of one game on this board (starforce, baluba)
	struct Roms {
		AssetRef<unsigned char> main_cpu;
		AssetRef<unsigned char> sub_cpu;
		AssetRef<uint32_t[8]> fg;
		AssetRef<uint32_t[16][2]> bg1;
		AssetRef<uint32_t[16][2]> bg2;
		AssetRef<uint32_t[16][2]> bg3;
		AssetRef<uint32_t[16][2]> sprites_16x16;
	};
	explicit starforce(const Roms &roms);

	unsigned char ioRead(unsigned short Addr) override;
	void ioWrite(unsigned short Addr, unsigned char Value) override;

	virtual uint8_t dsw1();  // read at 0xD004
	virtual uint8_t dsw2();  // read at 0xD005

private:
	void blit_tile_bg(short logical_row);
	void blit_tile_fg(short row, char col);
	void blit_sprite(short row, unsigned char s_idx);
	unsigned short calculate_color_starforce(unsigned char raw_palette_byte);
	void blit_background_line(short start_screen_row, int layer_num);
	unsigned char bg_color_group(unsigned char tile_code, int layer_num);

	// Latch per la comunicazione tra CPU principale e CPU audio
	unsigned char sound_latch = 0;
	unsigned char sound_latch_pending = 0; 
	unsigned char sound_irq_toggle = 0;
	
	// Aggiungi queste variabili per i DSW e gli input, se non le hai già
	unsigned short starforce_palette[512];

	unsigned char coinBackup = 0;
	unsigned char coinFrameCounter = 0;

	// ROM assets, mode and Arena block per game from romconv (<game>_arena_plan.h)
	AnyAsset<unsigned char> main_cpu_rom;
	AnyAsset<unsigned char> sub_cpu_rom;
	AnyAsset<uint32_t[8]> fg_tiles;
	AnyAsset<uint32_t[16][2]> bg1_tiles;
	AnyAsset<uint32_t[16][2]> bg2_tiles;
	AnyAsset<uint32_t[16][2]> bg3_tiles;
	AnyAsset<uint32_t[16][2]> sprites_16x16;  // 32x32 sprites are 4 of these

	// Cached: hot path reads these per access; data() checks the cache on every call.
	const unsigned char *rom_main_ptr;
	const unsigned char *rom_sub_ptr;
	Z80Map maps[2];  // main, sound CPU
	const uint32_t (*fg_ptr)[8];
	const uint32_t (*bg_ptr[3])[16][2];  // bg1..bg3
	const uint32_t (*spr16_ptr)[16][2];

	// Sprite/scroll/bg state as of the main CPU's vblank IRQ (MAME's render
	// point), handed to the video core via Seqlock (see seqlock.h).
	// prepare_frame()/render read video.*, never live RAM.
	// bg tile RAM is included: the half-rate render draws the bottom half
	// up to two frames later, and live tiles with a snapshot scroll expose
	// the row the game just streamed in at the bottom edge.
	static constexpr uint16_t BG_MAP_SIZE = 16 * 32; // tile cols x rows used
	struct VideoState {
		unsigned char sprite_ram[0x80];
		unsigned char bg_vram[3][BG_MAP_SIZE];  // layers 1..3
		uint16_t bg12_scroll_y; // layers 1+2: hw_control_ram 0x30/0x31
		uint8_t bg12_scroll_x;  // 0x35
		uint16_t bg3_scroll_y;  // layer 3: 0x20/0x21
		uint8_t bg3_scroll_x;   // 0x25
	};
	Seqlock<VideoState> vblank;
	VideoState video = {};

protected:
  Sn76489 sn[3] = {Sn76489(Sn76489::INC_2MHZ), Sn76489(Sn76489::INC_2MHZ), Sn76489(Sn76489::INC_2MHZ)};
};

#endif