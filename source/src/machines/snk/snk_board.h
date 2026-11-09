#ifndef SNK_BOARD_H
#define SNK_BOARD_H

#include "../mappedZ80.h"
#include "../../emulation/ym3526.h"
#include "../../emulation/ym3526fm.h"

// Render code of T.N.K III, HAL21 and the shared sprite blit, in RAM: from
// flash its speed on the ESP32 video core depends on the link layout.
// GAME_NO_IRAM (remote builds) keeps it in flash: the Pico 2 W remote
// build needs the RAM for its Arena.
#define SNK_RENDER_HOT GAME_IRAM

// SNK triple Z80 board (MAME snk/snk.cpp; Ikari Warriors, T.N.K III, ASO).
// CPU A and B (3.35 MHz) share video RAM and start each other's NMI by a
// read; both take IRQ0 at vblank. A sound Z80 (4 MHz) drives YM3526s
// through the sound_status register. The game supplies the memory maps,
// the bg layer and the sprite list; the board runs the CPUs, the sound
// chips, the inputs, the 36 x 28 text layer and the 3bpp sprite blit.
//
// ROT270 onto the panel, 216 columns centered in a 224 column viewport:
//   native x' (0..287) -> panel row 287 - x'
//   native y' (8..223) -> panel column y' - 8
class snkBoard : public mappedZ80 {
public:
  const int renderWidth() override { return OUT_W; }
  const int renderBuffer() override { return OUT_W * 2 * 8; }
  void renderAudio(int16_t *out, int n) override;

protected:
  static const uint8_t CPU_A = 0;
  static const uint8_t CPU_B = 1;
  static const uint8_t MAIN_CPUS = 2;
  static const uint8_t CPU_SOUND = 2;
  static const uint8_t MAX_CHIPS = 2;

  // action key: START with a COIN pin or the galagino controller, else EXTRA
  // (without a COIN pin BUTTON_START only follows a virtual coin, 600 ms late)
#ifdef INPUT_START_BUTTON
  static const unsigned int ACTION_KEY = BUTTON_START;
#else
  static const unsigned int ACTION_KEY = BUTTON_EXTRA;
#endif
  static const uint8_t IN_IDLE = 0xff;    // ports idle, unmapped reads
  static const uint8_t IN1_IDLE = 0x0f;   // stick ports (IN1, IN2) idle

  static const int WIDTH = 216;  // game columns
  static const int OUT_W = 224;  // panel viewport (224 or 240): game centered
  static const int MARGIN = (OUT_W - WIDTH) / 2;
  static const int NATIVE_W = 288; // native visible x, panel rows
  static const int VISIBLE_Y0 = 8; // first visible native y

  static const uint8_t TX_ROWS = 32;       // text RAM: 32 rows per column
  static const uint8_t TX_EDGE_COLS = 4;   // columns 0, 1, 34, 35 from page 2
  static const uint16_t TX_PAGE = 0x400;   // columns 2..33
  static const uint8_t MAX_SPRITES = 75;

  // what ends a wait loop of CPU A or B. WAKE_IRQ: its IRQ handler clears
  // the flag, skipped only with interrupts on (the loop may start with an
  // EI). WAKE_WRITE: the other CPU clears it (ASO B polls with interrupts
  // off), skipped any time: its write lands between slices
  enum IdleWake : uint8_t { WAKE_IRQ, WAKE_WRITE };
  // wait loop: PC, flag (memory[] offset), the flag bits that keep the CPU
  // waiting (IDLE_ALWAYS: EI / JR $, no flag); pc NO_IDLE = none
  struct IdleLoop {
    uint16_t pc;
    uint16_t flag;
    uint8_t busy;
    IdleWake wake;
  };
  // sound CPU idle (pc NO_IDLE = none):
  // - wait loop at pc, skipped while (memory[flag] & mask) == wait (Ikari:
  //   flag 0, ASO: bit 7 set, T.N.K III: bit 5 clear), charged in passes
  //   of `pass` cycles (the YM timers run on them)
  // - loops at loop_pc whose pass changes nothing while soundLoopIdle(pc)
  //   holds: whole passes skipped up to the chunk end
  static const uint8_t SOUND_LOOPS = 2;
  struct SoundIdle {
    uint16_t pc;
    uint16_t flag;
    uint8_t mask;
    uint8_t wait;
    uint32_t pass;
    uint16_t loop_pc[SOUND_LOOPS];
  };
  static const uint16_t NO_IDLE = 0xffff;
  static const uint8_t IDLE_ALWAYS = 0;

  // sound_status bits (MAME snk.cpp sndirq_update_callback): YM1 IRQ edge
  // (YM2 the next bit), busy (IN0), command pending
  static const uint8_t SND_YM1 = 0x01;
  static const uint8_t SND_BUSY = 0x04;
  static const uint8_t SND_CMD = 0x08;

  // visible sprite in draw order (later on top)
  struct SpriteDraw {
    int16_t sx, sy;     // native screen position of pixel (0, 0)
    const uint32_t *gfx; // first line (native x), 4 bits per pen along native y
    uint8_t color;      // palette base of its 8 pens
    uint8_t size;       // 16 or 32
    bool flip_y;        // pens along native y reversed
  };

  // ym/fm: the game's chips (members of the derived class)
  // rom_end_a, rom_end_b: end of the ROM of CPU A and B (T.N.K III, Ikari 0xc000)
  // idle_a2, idle_b2: a second wait loop of CPU A, B (Vanguard II)
  snkBoard(Ym3526 *ym, Ym3526Fm *fm, uint8_t chips, uint16_t rom_end_a, uint16_t rom_end_b,
           IdleLoop idle_a, IdleLoop idle_b, SoundIdle idle_snd, uint16_t snd_rom_end,
           IdleLoop idle_a2 = {NO_IDLE, 0, 0, WAKE_IRQ}, IdleLoop idle_b2 = {NO_IDLE, 0, 0, WAKE_IRQ});

  // per frame: CPUs in slices, then latchVideo() and the vblank IRQs
  void runSlices(int32_t main_cycles, int32_t sound_cycles);
  virtual void latchVideo() = 0;
  // sound CPU and chips for one slice; default: the YM3526 sound board
  virtual void runSound(int32_t cycles);
  // one instruction of a CPU outside snkBoard (a game's sound CPU); returns its cycles
  int stepCpu(Z80 &z, int32_t limit, const uint8_t *rom, uint16_t rom_end);
  void resetBoard();

  void assertNmi(uint8_t c);
  void ackNmi(uint8_t c) { nmi_line[c] = false; }

  // sound board
  void soundCommand(uint8_t value);
  void soundClear(uint8_t bits) { sound_status &= ~bits; }
  uint8_t ymStatus(uint8_t chip) { return ports[chip].readStatus(); }
  void ymAddress(uint8_t chip, uint8_t value);
  void ymData(uint8_t chip, uint8_t value);

  // ports: IN0 coin/start/busy, IN1 stick (joystick bootlegs), IN3 buttons
  uint8_t readIn0() const;
  static uint8_t readIn1(unsigned keys);
  uint8_t readIn3() const;

  // render
  uint16_t *stripLine(int l) const { return frame_buffer + OUT_W * l + MARGIN; }
  // text colors: one set for all chars (Ikari) or code >> 5 (T.N.K III)
  enum TextColor : uint8_t { TX_COLOR_FIXED, TX_COLOR_FROM_CODE };

  void markBlankChars(uint16_t count);
  void blitText(int x_top, const uint8_t *tx, const uint8_t (*edge)[TX_ROWS], uint16_t bank,
                uint16_t color_base, TextColor color);
  // spr_list[from, to) over the strip; from 0 starts a strip (no sprite
  // pixel covered yet). Two calls draw two groups around a layer.
  void blitSprites(int x_top, uint8_t from, uint8_t to);
  // a layer drawn over strip line l, panel columns [u, u + count): a shadow
  // there darkens the layer (bgIndex()), not a sprite under it
  void uncover(int l, int u, int count);
  // bg color index (color + pen) under panel column u of native column x
  virtual uint8_t bgIndex(int x, int u) const = 0;
  // a pass of the sound loop at pc (SoundIdle::loop_pc) would change nothing
  virtual bool soundLoopIdle(uint16_t pc) const { return false; }

  // ROMs and gfx (cached Asset::data() of the game)
  const uint8_t *rom_a = nullptr;
  const uint8_t *rom_b = nullptr;
  const uint8_t *rom_snd = nullptr;
  // memory maps of CPU A, B and the sound CPU, filled by the game's start()
  Z80Map maps[MAIN_CPUS + 1];
  const uint32_t (*chars)[8] = nullptr;
  const unsigned short *palette = nullptr;
  const unsigned short *bg_shadow = nullptr;
  // shadow of each sprite color (pen 6 over a sprite pixel); nullptr: black
  const unsigned short *sprite_shadow = nullptr;
  uint32_t blank_chars[512 / 32] = {}; // bit set: every pen transparent

  SpriteDraw spr_list[MAX_SPRITES];
  uint8_t spr_count = 0;

  // sound board (emulation core): latch, status bits (MAME sound_status)
  uint8_t sound_latch = 0;
  uint8_t sound_status = 0;

private:
  static const int COVER_WORDS = (WIDTH + 31) / 32; // blitSprites() pixel bits

  uint8_t spriteUnder(uint8_t n, int x, int u) const;
  uint16_t shadeSprite(uint8_t n, int x, int u) const;
  int stepZ80(Z80 &z, int32_t limit, const uint8_t *rom, uint16_t rom_end);
  void runCpu(uint8_t c, int32_t cycles);
  uint32_t skipLoop(uint16_t pc, uint32_t chunk, uint32_t to_irq, uint32_t now);
  bool soundIrq() const;
  uint32_t covered[8][COVER_WORDS] = {}; // blitSprites(): pixels drawn by a sprite
  void ymEdges();
  void tickYm(uint32_t cycles);

  Ym3526 *ports;
  Ym3526Fm *synths;
  const uint8_t chips;
  const uint16_t rom_end[MAIN_CPUS];
  const IdleLoop idle[MAIN_CPUS];
  const IdleLoop idle2[MAIN_CPUS];
  const SoundIdle idle_snd;
  const uint16_t snd_rom_end;

  // NMI lines: a read by the other CPU asserts, a write by the owner acks;
  // the Z80 takes NMI on the rising edge
  bool nmi_line[MAIN_CPUS] = {};
  bool nmi_pending[MAIN_CPUS] = {};
  bool irq_pending[MAIN_CPUS] = {}; // irq0_line_hold at vblank
  int32_t budget[MAIN_CPUS] = {};     // cycles owed to CPU A, B

  bool ym_irq[MAX_CHIPS] = {};
  uint8_t ym_addr[MAX_CHIPS] = {}; // latched register of each chip
  bool ym_rechunk = false;         // timer control written: end the runSound() chunk
  int32_t sound_budget = 0;
  // the sound CPU just ran EI: a Z80 takes no IRQ before the next
  // instruction (the handler's RETI), StepZ80 sets IFF1 at once
  bool sound_ei = false;

  // sound loop skip: cycles stepped so far, the loop measured, length of
  // its idle pass (0: not known), clock at the last idle pass start
  static const uint32_t NO_MARK = 0xffffffffu;
  uint32_t sound_clock = 0;
  uint16_t loop_at = NO_IDLE;
  uint32_t loop_pass = 0;
  uint32_t loop_mark = NO_MARK;
};

#endif
