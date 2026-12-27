#ifndef PANDORAS_H
#define PANDORAS_H

#include "../mappedZ80.h"
#include "../../emulation/ay8910.h"
#include "../../emulation/i8039_dac.h"
#include "../../emulation/seqlock.h"
#include "../../emulation/blit.h"
#include "../../cpus/m6809/m6809.h"
#include "pandoras_dipswitches.h"
#include "pandoras_logo.h"

// Pandora's Palace (Konami / Interlogic 1984), MAME konami/pandoras.cpp, set
// pandoras.
//
//   CPU A 6809 3.072 MHz <--RAM 0000-17ff, 6000-67ff (B: c000)--> CPU B 6809 3.072 MHz
//     game logic, scroll      sprites, tiles, shared work RAM       sprites, inputs, DIPs
//       | latch 1e00, IRQ 1c00
//       v
//   sound Z80 1.79 MHz, AY-3-8910 --latch a000, INT 8000--> i8039 7.16 MHz -> P1 8-bit DAC
//
// Video ROT90: native (X, Y) -> panel line X + 16, column 239 - Y.

// memory[] offsets: 0000-17ff as on the bus of both 6809s
#define PANDORAS_SPRITES  0x0800   // 64 x 4 bytes
#define PANDORAS_CRAM     0x1000
#define PANDORAS_VRAM     0x1400
#define PANDORAS_SHARED   0x1800   // A 6000-67ff, B c000-c7ff
#define PANDORAS_SND_RAM  0x2000   // Z80 2000-23ff
#define PANDORAS_RAM_END  0x2400
static_assert(PANDORAS_RAM_END <= RAMSIZE, "pandoras RAM exceeds memory[]");

class pandoras : public mappedZ80 {
protected:
  Asset<unsigned char, COMPRESSED> pandoras_rom_main;
  Asset<unsigned char, COMPRESSED> pandoras_rom_sub;
  Asset<unsigned char, COMPRESSED> pandoras_rom_sound;
  Asset<unsigned char, COMPRESSED> pandoras_rom_i8039;
  Asset<uint32_t[8], COMPRESSED> pandoras_tiles;
  Asset<uint32_t[32], COMPRESSED> pandoras_sprites;
  Asset<uint16_t, COMPRESSED> pandoras_rgb;
  Asset<unsigned char, COMPRESSED> pandoras_lut;

public:
  pandoras();
  uint8_t machineType() override { return MCH_PANDORAS; }
  void renderAudio(int16_t *out, int n) override;
  void reset() override;
  void start() override;

  unsigned char m6809_read(m6809_state *s, uint16_t addr) override;
  void m6809_write(m6809_state *s, uint16_t addr, uint8_t val) override;
  unsigned char m6809_read_opcode(m6809_state *s, uint16_t addr) override;

  void wrI8048_port(struct i8048_state_S *state, unsigned char port, unsigned char val) override;
  unsigned char rdI8048_port(struct i8048_state_S *state, unsigned char port) override;
  unsigned char rdI8048_xdm(struct i8048_state_S *state, unsigned char addr) override;
  unsigned char rdI8048_rom(struct i8048_state_S *state, unsigned short addr) override;

  void run_frame(void) override;
  void prepare_frame(void) override;
  void render_row(short row) override;
#ifdef LED_PIN
  static const CRGB MENU_LEDS[NUM_LEDS];
  void gameLeds(CRGB *leds) override;
#endif
  static const Logo &logo(void) { return pandoras_logo; }

protected:
  // sound Z80
  unsigned char ioRead(unsigned short Addr) override;
  void ioWrite(unsigned short Addr, unsigned char Value) override;

private:
  static const int SPRITE_BYTES = 0x100;

  // Render input latched at vblank (seqlock.h)
  struct VideoState {
    uint8_t vram[0x400], cram[0x400];
    uint8_t sprites[SPRITE_BYTES];
    uint8_t scroll_y;
  };

  // 6809 RAM and ROM pages, in the Arena. B's writes to the shared RAM go
  // through m6809_write: they wake A (mainIdle)
  struct CpuMaps {
    MemMap main, sub;
  };

  void mapCpus(void);
  void writeLatch(uint8_t bit, bool on);
  uint8_t readInputs(uint16_t addr);
  bool mainIdle(void);
  static void pollInterrupts(m6809_state &c);
  void runMain(void);
  void runSub(void);
  void runSound(void);
  void publishVideo(void);
  void drawTiles(const blit::Strip &strip, uint8_t tx, bool front);
  void drawSprite(const blit::Strip &strip, const uint8_t *s);

  m6809_state main_cpu, sub_cpu;
  CpuMaps *maps = nullptr;
  Z80Map map;  // sound Z80
  I8039Dac dac{7159090 / 15, 1};
  Seqlock<VideoState> vblank;
  VideoState video = {};

  bool main_irq_enable = false, sub_irq_enable = false;  // LS259 Q0, Q6
  bool sub_held = true;           // LS259 Q7 = 0: B in reset
  bool main_firq = false, sub_firq = false;  // last value of the trigger registers
  bool main_waits = false;        // A did a whole pass of its idle loop
  int main_debt = 0, sub_debt = 0;  // cycles to run
  uint8_t scroll_y = 0;

  uint8_t sound_latch = 0, i8039_latch = 0;
  bool i8039_start = false;       // INT asked for, raised with the latch
  bool snd_irq = false;           // held until the Z80 takes it
  uint8_t ay_addr = 0;
  uint8_t i8039_status = 0;       // P2 b5 -> AY port A b0
  uint32_t snd_cycles = 0;        // for the timer on AY port B
  int32_t snd_debt = 0;           // Z80 cycles * lines per frame

  const uint8_t *main_rom = nullptr, *sub_rom = nullptr, *sound_rom = nullptr, *i8039_rom = nullptr;
  const uint32_t (*tiles)[8] = nullptr;
  const uint32_t (*sprite_gfx)[32] = nullptr;

  uint16_t cmap_tiles[16][16];     // RGB565 per color and pen
  uint16_t cmap_sprites[16][16];
  uint16_t sprite_opaque[16];      // bit p: sprite pen p drawn (lookup != 0)

  // MAME's mix (AY 0.4 per voice, DAC +-0.12) would be gain 14 next to the
  // DAC's 1, which clips; 8 leaves headroom, 11 does not
  static const uint32_t AY_CLOCK = 1789772;
  static const uint8_t AY_GAIN = 8;
  Ay8910 ay[1] = {Ay8910(AY_CLOCK, AY_GAIN)};
};

#endif
