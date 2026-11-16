#ifndef FANTASY_BOARD_H
#define FANTASY_BOARD_H

#include "../../cpus/m6502/m6502.h"
#include "../../emulation/mem_map.h"
#include "../machineBase.h"
#include "../vanguard/snk6502_sound.h"
#include "../vanguard/snk6502_video.h"

// SNK Fantasy board (MAME snk/snk6502.cpp fantasy, Nibbler on the same
// board): one M6502, 1 KB each of fg codes, bg codes and colors at
// 0x0400, CPU-written fg chars at 0x1000, video as snk6502_video.h, sound
// as snk6502_sound.h (Fantasy voices). The game supplies the ROMs, the
// DIP switches and Fantasy its speech.
class fantasyBoard : public machineBase, protected Snk6502Sound::Host {
public:
  void start() override;
  void reset() override;
  void run_frame() override;
  void prepare_frame() override;
  void render_row(short row) override;
  void init(Input *input, unsigned short *framebuffer, sprite_S *spritebuffer,
            unsigned char *memorybuffer) override {
    machineBase::init(input, framebuffer, spritebuffer, memorybuffer);
    sound.reset(soundregs);
  }
  void renderAudio(int16_t *out, int n) override { sound.render(soundregs, out, n); }

protected:
  fantasyBoard(uint8_t dsw, const unsigned char *proms);

  // Snk6502Sound::Host
  uint8_t soundRom(uint16_t addr) override;
  bool musicMuted(int ch) override { return music_muted[ch]; }

  // 0x2400 write: speech board (Fantasy)
  virtual void speechWrite(uint8_t value) {}

  // cached Asset::data(), set by the game's constructor
  const unsigned char *rom_ptr = nullptr;
  const unsigned char *sound_rom_ptr = nullptr;  // read per audio sample
  uint16_t sound_rom_size = 0;
  const uint16_t (*bg_tiles)[8] = nullptr;       // 512 ROM tile cells

private:
  void mapMemory();
  void setRamPointers();
  static uint8_t main_read(m6502_t *, uint16_t);
  static void main_write(m6502_t *, uint16_t, uint8_t);
  void set_music_level(unsigned char channel, bool enabled);
  static uint16_t pen(unsigned char prom);

  const uint8_t dsw;
  const unsigned char *proms;
  m6502_t m_cpu;
  MemMap map;  // RAM and ROM pages of m_cpu
  unsigned char *fg_ram = nullptr, *bg_ram = nullptr, *color_ram = nullptr, *char_ram = nullptr;
  unsigned short palette[64] = {};
  unsigned char scroll_x = 0, scroll_y = 0, backcolor = 0, charbank = 0, flip_screen = 0;
  volatile bool music_muted[3] = {true, true, true};
  bool coin_down = false;

  // RAM chars as cells in the Arena, decoded in prepare_frame()
  uint16_t (*fg_tiles)[8] = nullptr;
  volatile unsigned char fg_dirty[256] = {};  // char written, decode pending

  Snk6502Sound sound;
};

#endif
