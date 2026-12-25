#ifndef GYRUSS_H
#define GYRUSS_H

#include "../mappedZ80.h"
#include "../../emulation/ay8910.h"
#include "../../emulation/dc_block.h"
#include "../../emulation/seqlock.h"
#include "gyruss_palette.h"
#include "gyruss_dipswitches.h"
#include "gyruss_logo.h"

// Gyruss (MAME konami/gyruss.cpp): main Z80, sub 6809 (Konami-1), audio Z80
// with 5 AY-3-8910 and an i8039 drum MCU. All CPUs run on the emulation
// core, interleaved per scanline in run_frame().
//
//   main Z80 --latch + IRQ--> audio Z80 --AY regs--> renderAudio (video core)
//      |                          \--soundlatch2 + IRQ--> i8039 --DAC--> drum ring
//      +--shared RAM-- sub 6809 (sprites)

// drums: 1 = i8039 emulated and mixed with the 5 AY, 0 = off
#ifndef GYRUSS_ENABLE_DRUMS
#define GYRUSS_ENABLE_DRUMS 1
#endif

class gyruss : public mappedZ80 {
protected:
  // ROM assets, unpacked into the Arena on first data()
  Asset<unsigned char, COMPRESSED> gyruss_rom_audio;
  Asset<unsigned char, COMPRESSED> gyruss_rom_i8039;
  Asset<unsigned char, COMPRESSED> gyruss_rom_main;
  Asset<unsigned char, COMPRESSED> gyruss_rom_sub_raw;
  Asset<uint32_t[16], COMPRESSED> gyruss_sprites;
  Asset<unsigned short[8], COMPRESSED> gyruss_tilemap;

public:
  gyruss();

  void start() override;
  void reset() override;

  uint8_t machineType() override { return MCH_GYRUSS; }
  // 5 AY + i8039 drum DAC from the ring run_frame() fills, DC tracked out
  // (~40 Hz high-pass against the 8039 idle offset). Never step the 8039
  // here: stepping it on the video core froze gyruss on the device.
  void renderAudio(int16_t *out, int n) override {
    Ay8910::renderBank(ay, soundregs, out, n);
    for (int i = 0; i < n; i++) {
      out[i] += drums.filter(drumSample());
    }
  }
  signed char useVideoHalfRate() override { return 1; }
  signed char videoFlipY() override { return 0; }
  signed char videoFlipX() override { return 1; }

  void outZ80(unsigned short Port, unsigned char Value) override;
  unsigned char inZ80(unsigned short Port) override;

  unsigned char m6809_read(m6809_state *s, uint16_t addr) override;
  void m6809_write(m6809_state *s, uint16_t addr, uint8_t val) override;
  unsigned char m6809_read_opcode(m6809_state *s, uint16_t addr) override;

  // i8039 drum MCU: the audio Z80 writes the sample command to soundlatch2
  // (port 0x18) and pulses the 8039's IRQ (port 0x14); the 8039 reads the
  // command from BUS / MOVX and plays the sample on P1 (DAC).
  void wrI8048_port(struct i8048_state_S *state, unsigned char port, unsigned char val) override;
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

protected:
  unsigned char ioRead(unsigned short Addr) override;
  void ioWrite(unsigned short Addr, unsigned char Value) override;

private:
  // memory[] layout
  static const uint16_t CRAM = 0x0000;       // main 8000-83FF: color RAM
  static const uint16_t VRAM = 0x0400;       // main 8400-87FF: video RAM
  static const uint16_t WRAM = 0x0800;       // main 9000-9FFF: work RAM
  static const uint16_t AUDIO_RAM = 0x1800;  // audio 6000-63FF
  // copy of the i8039 ROM: its fetches from flash evicted the Z80 / 6809
  // code from the cache on the emulation core
  static const uint16_t I8039_ROM = 0x2000;
  static const uint16_t I8039_ROM_SIZE = 0x1000;
  static_assert(I8039_ROM + I8039_ROM_SIZE <= RAMSIZE, "gyruss RAM does not fit memory[]");

  static const uint8_t CPU_MAIN = 0;
  static const uint8_t CPU_AUDIO = 1;

  // drum sample ring, single producer (run_frame, emulation core) and
  // single consumer (drumSample, video core): indices masked, no lock
  static const uint16_t DRUM_RING = 1024;  // power of 2
  static const uint16_t DRUM_FILL = 768;   // ~32 ms ahead at 24 kHz
  // most samples per frame (the audio takes 400): spreads a refill
  static const uint16_t DRUM_BURST = 512;
  static const int DRUM_VOLUME = 2;
  // 8039 instructions per 24 kHz sample: drum tempo and pitch
  static const int DRUM_STEPS = 10;
  static const uint8_t DAC_CENTER = 128;

  void mapMain();
  void mapSub();
  void runAudio(int steps);
  uint8_t audioTimer() const;
  bool mainIdle();
  bool drumIdle();
  void prepareSprites(const unsigned char *sr);
  void produceDrumSamples();

  // One sample a call (24 kHz) from the ring; an empty ring repeats the
  // last sample.
  int drumSample() {
#if GYRUSS_ENABLE_DRUMS
    if (drum_rd != drum_wr) {
      drum_last = drum_ring[drum_rd];
      drum_rd = (drum_rd + 1) & (DRUM_RING - 1);
    }
    return ((int)drum_last - DAC_CENTER) * DRUM_VOLUME;
#else
    return 0;
#endif
  }

  Z80Map maps[2];  // main and audio Z80
  MemMap *sub_map = nullptr;  // sub 6809, in the Arena

  // sub 6809
  m6809_state sub_cpu;
  unsigned char sub_ram[0x800];     // sub 4000-47FF
  unsigned char shared_ram[0x800];  // main A000-A7FF, sub 6000-67FF

  // audio
  unsigned char sound_latch;
  bool sound_irq;           // main C080: audio Z80 IRQ held until taken
  uint8_t ay_address[5];
  uint32_t audio_cycles;    // audio Z80 clock, approximate (AY3 port A timer)
  int32_t audio_steps = 0;  // audio steps owed to the next scanline

  // i8039 drum MCU
  struct i8048_state_S i8039_cpu;
  uint8_t soundlatch2;      // command from the audio Z80
  uint8_t i8039_dac;        // P1: current DAC sample
  bool i8039_irq;           // pulsed by the audio Z80
  unsigned char drum_ring[DRUM_RING];
  volatile uint16_t drum_wr, drum_rd;
  unsigned char drum_last;  // last consumed sample (empty ring)

  // video
  unsigned char flip_screen;
  unsigned char scanline_counter;
  unsigned char multiplexUsed;
  unsigned char multiplexUsedPart1 = 0;

  // cached in the ctor: the hot paths read these per access
  const unsigned char *main_rom_ptr = nullptr;
  const unsigned char *audio_rom_ptr = nullptr;
  const unsigned char *sub_raw_ptr = nullptr;
  const unsigned short (*tile_cells)[8] = nullptr;  // 8 x 8, 2bpp cells
  const uint32_t (*sprite_cells)[16] = nullptr;     // 16 x 8, 4bpp cells

  // Sprite RAM as of the vblank IRQ, handed to the video core via Seqlock
  // (see seqlock.h). The sub CPU multiplexes sprites: first set captured at
  // its first scanline read (0x0000), second set left in sprite RAM at
  // vblank. Reading either live from prepare_frame() races run_frame().
  static const uint8_t SPRITE_OFFS = 0x40;   // sprite RAM 0x4040-0x40FF
  static const uint8_t SPRITE_BYTES = 0xC0;  // 48 sprites x 4 bytes
  struct VideoState {
    unsigned char first[SPRITE_BYTES];
    unsigned char second[SPRITE_BYTES];
    unsigned char multiplexed;  // first set captured this frame
  };
  unsigned char multiplex[SPRITE_BYTES];  // first set, emulation core only
  Seqlock<VideoState> vblank;
  VideoState video = {};

  static const uint32_t AY_CLOCK = 1789772;
  static const uint8_t AY_GAIN = 3;
  Ay8910 ay[5] = {Ay8910(AY_CLOCK, AY_GAIN, Ay8910::NO_PERIOD0_ENV), Ay8910(AY_CLOCK, AY_GAIN, Ay8910::NO_PERIOD0_ENV),
                  Ay8910(AY_CLOCK, AY_GAIN, Ay8910::NO_PERIOD0_ENV), Ay8910(AY_CLOCK, AY_GAIN, Ay8910::NO_PERIOD0_ENV),
                  Ay8910(AY_CLOCK, AY_GAIN, Ay8910::NO_PERIOD0_ENV)};
  DcTrack drums;
};

#endif
