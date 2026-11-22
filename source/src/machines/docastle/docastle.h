#ifndef DOCASTLE_H
#define DOCASTLE_H

#include "../mappedZ80.h"
#include "../../emulation/any_asset.h"
#include "../../emulation/seqlock.h"
#include "../../emulation/sn76489.h"
#include "docastle_dipswitches.h"
#include "docastle_logo.h"
#include "docastle_arena_plan.h"

// Mr. Do's Castle (Universal 1983), MAME 0.289 universal/docastle.cpp:
// main and slave Z80 at 4 MHz talking through a one byte latch, slave reads
// the inputs (TMS1025 mux) and drives 4 SN76489A. The third Z80 only
// forwards sprite RAM to the sprite chip; like MAME it is not emulated.
//
// Screen 240x192. ROT270 (docastle): native (x 8-247, y 0-191) -> panel
// row 24 + 247 - x, column 16 + y (192 of 224 columns, 240 of 288 rows).
// ROT0 (dorunrun): panel row 48 + y, column x - 8 (240 columns, 192 rows).

// memory[] offsets
#define DOCASTLE_MEM_MAIN_RAM  0x0000  // 8000-97ff (dorunrun 2000-37ff)
#define DOCASTLE_MEM_SPRITES   0x1800  // 9800-99ff (dorunrun 3800-39ff)
#define DOCASTLE_MEM_VIDEO     0x1a00  // b000-b3ff
#define DOCASTLE_MEM_COLOR     0x1e00  // b400-b7ff
#define DOCASTLE_MEM_SLAVE_RAM 0x2200  // slave 8000-87ff
#define DOCASTLE_MEM_END       0x2a00
static_assert(DOCASTLE_MEM_END <= RAMSIZE, "docastle RAM does not fit");

class docastle : public mappedZ80 {
protected:
  // Universal games on this board differ in ROMs, address maps (MAME
  // docastle_map / dorunrun_map), orientation, tile priority, DIPs, idle
  // loops and game state address (Do! Run Run, Mr. Do's Wild Ride: subclasses)
  enum MapLayout : uint8_t { DOCASTLE_MAP, DORUNRUN_MAP };
  enum Orientation : uint8_t { ROT270, ROT0 };
  enum TileFront : uint8_t {
    TILE_PENS_HIGH_FRONT,  // tile pens 8-15 over sprites (transmask 0x00ff)
    TILE_PENS_LOW_FRONT    // tile pens 0-7 over sprites (dorunrun, 0xff00)
  };
  struct Roms {
    AssetRef<unsigned char> main, slave;
    AssetRef<uint32_t[8]> tiles;
    AssetRef<uint32_t[16][2]> sprites;
    const uint16_t *palette;
  };
  struct Variant {
    MapLayout map;
    Orientation orientation;
    TileFront tileFront;
    uint16_t mainIdlePc;        // ei / jr $: left by the IRQ only; 0: none
    uint16_t mainPollPc;        // loop while main RAM byte mainPollRam has a mainPollBit set
    uint16_t mainPollRam;       // offset in main RAM
    uint8_t mainPollBit;
    uint16_t slaveIdlePc;       // loop until slave RAM byte slaveIrqCountRam reaches 8
    uint16_t slaveIrqCountRam;  // offset in slave RAM
    uint16_t gameStateRam;      // main RAM offset: 0 attract, 1 credit (LEDs)
    uint8_t dsw1, dsw2;
    bool startButton2;          // START also presses BUTTON2 (FIRE is BUTTON1)
  };
  docastle(const Roms &r, const Variant &v);

private:
  AnyAsset<unsigned char> main_rom_asset;
  AnyAsset<unsigned char> slave_rom_asset;
  AnyAsset<uint32_t[8]> tiles_asset;
  AnyAsset<uint32_t[16][2]> sprites_asset;

public:
  docastle();

  uint8_t machineType() override { return MCH_DOCASTLE; }

  void reset() override;
  void start() override;
  void run_frame(void) override;
  void prepare_frame(void) override;
  void render_row(short row) override;
  const int renderWidth() override { return variant.orientation == ROT0 ? ROT0_WIDTH : OUT_WIDTH; }
  const int renderBuffer() override { return renderWidth() * 2 * 8; }
  void renderAudio(int16_t *out, int n) override;
  static const Logo &logo(void) { return docastle_logo; }
#ifdef LED_PIN
  static const CRGB MENU_LEDS[NUM_LEDS];
  void gameLeds(CRGB *leds) override;
#endif

protected:
  bool creditWaiting() const;
#ifdef LED_PIN
  void creditBlink(CRGB *leds, const CRGB *menu, const CRGB &color);
#endif
  unsigned char ioRead(unsigned short Addr) override;
  void ioWrite(unsigned short Addr, unsigned char Value) override;

private:
  static const int OUT_WIDTH = 224;   // ROT270
  static const int ROT0_WIDTH = 240;
  static const int TILE_BYTES = 0x400;
  static const int SPRITE_BYTES = 0x200;

  // Render input, latched right before the main CPU's vblank IRQ (seqlock.h).
  struct VideoState {
    uint8_t video[TILE_BYTES];
    uint8_t color[TILE_BYTES];
    uint8_t sprites[SPRITE_BYTES];
  };
  Seqlock<VideoState> vblank;
  VideoState video;  // render copy, video core only

  int stepMain();
  int stepSlave();
  bool mainIdle();
  bool slaveIdle();
  bool latchReadBlocks();
  uint8_t readInputs(uint8_t offset);
  uint8_t inputPort(uint8_t select);
  // opcode byte at a main CPU address through the map, 0xff if unmapped
  uint8_t mainFetchByte(uint16_t addr) const {
    const uint8_t *page = maps[0].fetchPage(addr);  // main CPU
    return page ? page[Z80Map::offset(addr)] : 0xff;
  }
  void mapMain();
  void renderTiles0(int strip);
  void renderSprites0(int strip);
  void renderTiles(int strip);
  void renderSprites(int strip);

  // Latch between the CPUs. A main write holds main in WAIT until the slave
  // reads it; a main read waits for a slave write since main's last access.
  uint8_t latch = 0;
  bool main_wait = false;
  bool latch_fresh = false;  // slave wrote, main has not read it yet
  bool slave_nmi = false;
  bool main_irq = false;
  bool slave_irq = false;
  int sn_wait = 0;         // slave cycles lost to SN76489A READY this step
  int main_carry = 0;      // cycles run past the end of the last frame
  int slave_carry = 0;

  // COIN as a pulse from the button's rising edge: the games reject a coin
  // input held longer than ~10 frames (coin jam)
  bool coin_last = false;
  uint8_t coin_frames = 0;

  // TMS1025 pair: select latched after each read, data from the previous one
  uint8_t mux_select = 0;
  uint8_t mux_data = 0;

  // strip buffers, video core only
  uint8_t fg[8][ROT0_WIDTH];       // tile pixel drawn over sprites (TileFront)
  uint8_t covered[8][ROT0_WIDTH];  // MAME priority bitmap: pixel taken by a sprite

  // Cached: hot path reads these per access.
  // addresses that differ between the map layouts (docastle.cpp BUS)
  struct BusMap {
    uint16_t mainRam;      // 0x1800 bytes main RAM
    uint16_t mainSprites;  // 0x200 bytes sprite RAM, in a page left to ioRead / ioWrite
    uint16_t mainNmi;      // write: slave NMI
    uint16_t slaveLatch;   // 2 KB page, the latch (main: always a000)
    uint16_t slaveSound;   // 4 KB: SN76489A 1-4 at + 0x000/0x400/0x800/0xc00
  };
  static const BusMap BUS[2];  // by MapLayout
  const Variant variant;
  const BusMap bus;  // of variant.map, copied to RAM: read per I/O access
  const uint16_t *palette;
  bool fg_high;       // TileFront: tile pens 8-15 (true) or 0-7 drawn over sprites
  uint8_t blink = 0;  // LED blink frame counter
  const unsigned char *main_rom = nullptr;
  const unsigned char *slave_rom = nullptr;
  Z80Map maps[2];  // main, slave Z80
  const uint32_t (*tiles)[8] = nullptr;
  const uint32_t (*sprite_gfx)[16][2] = nullptr;

  Sn76489 sn[4] = {Sn76489(Sn76489::INC_4MHZ), Sn76489(Sn76489::INC_4MHZ),
                   Sn76489(Sn76489::INC_4MHZ), Sn76489(Sn76489::INC_4MHZ)};
};

#endif
