#include "../../catalog.h"
#if defined(GAME_IKARI) || defined(GAME_TNK3) || defined(GAME_HAL21) || defined(GAME_VANGRD2) || defined(GAME_ASO)

#include "snk_board.h"

// Z80 opcode cycle table (static in Tables.h). A host test including
// Z80.c already has it.
#ifndef SNK_Z80_TABLES_INCLUDED
#include "../../cpus/z80/Tables.h"
#endif

// CPU A and B interleaved in slices (MAME runs them in 1/6000 s quanta,
// 100 per frame)
static const uint8_t SLICES = 16;
static const int MIN_STEP_CYCLES = 4;
static const uint8_t OP_EI = 0xfb;

static const uint8_t YM_TIMER_CTRL = 0x04; // YM3526 register 4: timer start, mask, reset
static const uint8_t AUDIO_MARKS = 6;      // render() calls per frame, one mark each
static const uint32_t OUT_RATE = 24000;
// Ikari play peaks ~1080, ~0.2 % of attract samples clip at AUDIO_MAX. Level kept
// high: the 8 bit ESP32 DAC hisses on quiet passages
static const int FM_SHIFT = 3;

// the sound IRQ is sound_status & SND_IRQS (YM edges, command)
static const uint8_t SND_IRQS = 0x0b;

// IN0, active low but busy
static const uint8_t IN0_COIN1 = 0x01;
static const uint8_t IN0_START1 = 0x08;
static const uint8_t IN0_BUSY = 0x20; // active high

// IN1 of the joystick bootlegs: a direction flips its stick bit and a
// rotary bit of IN1_IDLE
static const uint8_t IN1_UP = 0x21;
static const uint8_t IN1_DOWN = 0x42;
static const uint8_t IN1_LEFT = 0x84;
static const uint8_t IN1_RIGHT = 0x18;

// IN3, active low
static const uint8_t IN3_FIRE = 0x01;
static const uint8_t IN3_BUTTON2 = 0x02;

static const uint8_t TX_CLEAR = 15;
static const uint8_t TX_ROWS_SHOWN = 27; // 216 / 8
static const uint8_t TX_COLOR_SHIFT = 5; // TX_COLOR_FROM_CODE: color = code >> 5
static const uint8_t SPR_CLEAR = 7;
static const uint8_t SPR_SHADOW = 6;
static const uint32_t SPR_CLEAR_WORD = 0x77777777;

snkBoard::snkBoard(Ym3526 *ym, Ym3526Fm *fm, uint8_t chips, uint16_t rom_end_a, uint16_t rom_end_b,
                   IdleLoop idle_a, IdleLoop idle_b, SoundIdle idle_snd, uint16_t snd_rom_end,
                   IdleLoop idle_a2, IdleLoop idle_b2)
  : ports(ym), synths(fm), chips(chips), rom_end{rom_end_a, rom_end_b}, idle{idle_a, idle_b},
    idle2{idle_a2, idle_b2}, idle_snd(idle_snd), snd_rom_end(snd_rom_end) {}

void snkBoard::resetBoard() {
  for (uint8_t c = 0; c < MAIN_CPUS; c++) {
    nmi_line[c] = false;
    nmi_pending[c] = false;
    irq_pending[c] = false;
    budget[c] = 0;
  }
  sound_latch = 0;
  sound_status = 0;
  sound_budget = 0;
  ym_rechunk = false;
  sound_ei = false;
  sound_clock = 0;
  loop_at = NO_IDLE;
  loop_pass = 0;
  loop_mark = NO_MARK;
  for (uint8_t i = 0; i < chips; i++) {
    ym_irq[i] = false;
    ym_addr[i] = 0;
    ports[i].reset();
    synths[i].reset();
  }
}

uint8_t snkBoard::readIn0() const {
  const unsigned int keys = input->buttons_get();
  uint8_t v = IN_IDLE & ~IN0_BUSY;
  if (keys & BUTTON_COIN) {
    v &= ~IN0_COIN1;
  }
  if (keys & BUTTON_START) {
    v &= ~IN0_START1;
  }
  if (sound_status & SND_BUSY) {
    v |= IN0_BUSY;
  }
  return v;
}

uint8_t snkBoard::readIn1(unsigned keys) {
  uint8_t v = IN1_IDLE;
  if (keys & BUTTON_UP) {
    v ^= IN1_UP;
  }
  if (keys & BUTTON_DOWN) {
    v ^= IN1_DOWN;
  }
  if (keys & BUTTON_LEFT) {
    v ^= IN1_LEFT;
  }
  if (keys & BUTTON_RIGHT) {
    v ^= IN1_RIGHT;
  }
  return v;
}

// FIRE: button 1; the action key: button 2 (Ikari grenade, T.N.K III cannon)
uint8_t snkBoard::readIn3() const {
  const unsigned int keys = input->buttons_get();
  uint8_t v = IN_IDLE;
  if (keys & (BUTTON_FIRE | BUTTON_L1)) {
    v &= ~IN3_FIRE;
  }
  if (keys & (ACTION_KEY | BUTTON_B | BUTTON_R1)) {
    v &= ~IN3_BUTTON2;
  }
  return v;
}

// rising edge of the NMI line: taken once until the owner acks
void snkBoard::assertNmi(uint8_t c) {
  if (!nmi_line[c]) {
    nmi_line[c] = true;
    nmi_pending[c] = true;
  }
}

void snkBoard::soundCommand(uint8_t value) {
  sound_latch = value;
  sound_status |= SND_CMD | SND_BUSY;
  game_started = 1; // first command comes after the boot test
}

// One instruction; returns its cycles. rom, rom_end: the CPU's ROM (in
// locals of the caller: StepZ80 calls out, members would be reloaded). ICount starts at the cycles left
// (limit) minus the opcode's: StepZ80 subtracts the prefixed opcode's and
// repeats a block opcode (LDIR) while ICount stays positive, so a copy
// costs one step, not one per byte. Nothing can interrupt within a slice
// (the other CPU raises the NMI, the frame the IRQ).
__attribute__((always_inline)) inline int snkBoard::stepZ80(Z80 &z, int32_t limit, const uint8_t *rom,
                                                          uint16_t rom_end) {
  const uint16_t pc = z.PC.W;
  const uint8_t op = pc < rom_end ? rom[pc] : opZ80(pc);
  z.ICount = limit - Cycles[op];
  StepZ80(&z);
  if (op == OP_EI) {
    return Cycles[op]; // EI parks ICount at 1 for RunZ80
  }
  const int used = limit - z.ICount;
  return used > MIN_STEP_CYCLES ? used : MIN_STEP_CYCLES;
}

int GAME_IRAM snkBoard::stepCpu(Z80 &z, int32_t limit, const uint8_t *rom, uint16_t rom_end) {
  return stepZ80(z, limit, rom, rom_end);
}

// The overshoot is carried to the next slice. A wait loop for the vblank
// IRQ handler (no IRQ or NMI pending) ends the slice: the rest is dropped.
void GAME_IRAM HAL_HOT_CODE snkBoard::runCpu(uint8_t c, int32_t cycles) {
  selectCpu(c, maps[c]);
  const uint8_t *rom = c == CPU_A ? rom_a : rom_b;
  const uint16_t end = rom_end[c];
  Z80 &z = cpu[c];
  int32_t left = budget[c] + cycles;
  const uint16_t idle_pc = idle[c].pc;
  const uint8_t idle_busy = idle[c].busy;
  const IdleWake idle_wake = idle[c].wake;
  const uint8_t *idle_flag = memory + idle[c].flag;
  const uint16_t idle_pc2 = idle2[c].pc;
  const uint8_t idle_busy2 = idle2[c].busy;
  const IdleWake idle_wake2 = idle2[c].wake;
  const uint8_t *idle_flag2 = memory + idle2[c].flag;

  // the other CPU raised it before this slice
  if (nmi_pending[c] && left > 0) {
    nmi_pending[c] = false;
    IntZ80(&z, INT_NMI);
  }
  while (left > 0) {
    const bool irq_on = z.IFF & IFF_1;
    // irq0_line_hold: held until the CPU enables interrupts
    if (irq_on && irq_pending[c]) {
      irq_pending[c] = false;
      IntZ80(&z, INT_RST38);
    } else if ((z.PC.W == idle_pc && (idle_busy == IDLE_ALWAYS || (*idle_flag & idle_busy)) &&
                (irq_on || idle_wake == WAKE_WRITE)) ||
               (z.PC.W == idle_pc2 && (idle_busy2 == IDLE_ALWAYS || (*idle_flag2 & idle_busy2)) &&
                (irq_on || idle_wake2 == WAKE_WRITE))) {
      budget[c] = 0;
      return;
    }
    left -= stepZ80(z, left, rom, end);
  }
  budget[c] = left;
}

void snkBoard::ymAddress(uint8_t chip, uint8_t value) {
  ports[chip].writeAddress(value);
  ym_addr[chip] = value;
}

// a timer control write (start, mask) moves the next IRQ: runSound()
// recomputes its chunk end
void snkBoard::ymData(uint8_t chip, uint8_t value) {
  ports[chip].writeData(value);
  ymEdges();
  if (ym_addr[chip] == YM_TIMER_CTRL) {
    ym_rechunk = true;
  }
}

bool GAME_IRAM snkBoard::soundIrq() const {
  return sound_status & SND_IRQS;
}

// a rising YM IRQ line sets its status bit, which stays until acked
void snkBoard::ymEdges() {
  for (uint8_t i = 0; i < chips; i++) {
    const bool irq = ports[i].irq();
    if (irq && !ym_irq[i]) {
      sound_status |= SND_YM1 << i;
    }
    ym_irq[i] = irq;
  }
}

void GAME_IRAM snkBoard::tickYm(uint32_t cycles) {
  for (uint8_t i = 0; i < chips; i++) {
    ports[i].tick(cycles);
  }
  ymEdges();
}

// steps the sound CPU in chunks that end at the next timer overflow, so a
// timer IRQ lands within one instruction; the overshoot is carried
void GAME_IRAM snkBoard::runSound(int32_t cycles) {
  selectCpu(CPU_SOUND, maps[CPU_SOUND]);
  const uint8_t *rom = rom_snd;
  const uint16_t rom_end = snd_rom_end;
  const uint16_t idle_pc = idle_snd.pc;
  const uint32_t idle_pass = idle_snd.pass;
  const uint8_t idle_mask = idle_snd.mask;
  const uint8_t idle_wait = idle_snd.wait;
  const uint8_t *idle_flag = memory + idle_snd.flag;
  const uint16_t loop_pc0 = idle_snd.loop_pc[0];
  const uint16_t loop_pc1 = idle_snd.loop_pc[1];
  Z80 &z = cpu[CPU_SOUND];
  sound_budget += cycles;
  while (sound_budget > 0) {
    uint32_t to_irq = UINT32_MAX;
    for (uint8_t i = 0; i < chips; i++) {
      const uint32_t next = ports[i].cyclesToIrq();
      to_irq = next < to_irq ? next : to_irq;
    }
    uint32_t chunk = (uint32_t)sound_budget < to_irq ? sound_budget : to_irq;
    chunk = chunk ? chunk : 1;

    uint32_t used = 0;
    while (used < chunk) {
      if (soundIrq() && (z.IFF & IFF_1) && !sound_ei) {
        IntZ80(&z, INT_RST38);
        loop_pass = 0; // the handler may change what a pass does
        loop_mark = NO_MARK;
      }
      sound_ei = false; // a step or a skipped pass runs the next instruction
      // whole idle passes to the chunk end: the IRQ comes at its end
      if (z.PC.W == idle_pc && (z.IFF & IFF_1) && (*idle_flag & idle_mask) == idle_wait) {
        used += (chunk - used + idle_pass - 1) / idle_pass * idle_pass;
        break;
      }
      if (z.PC.W == loop_pc0 || z.PC.W == loop_pc1) {
        used += skipLoop(z.PC.W, chunk, to_irq, used);
        if (used >= chunk) {
          break;
        }
      }
      const uint8_t iff = z.IFF;
      used += stepZ80(z, chunk - used, rom, rom_end);
      sound_ei = !(iff & IFF_1) && (z.IFF & IFF_1);
      if (ym_rechunk) {
        ym_rechunk = false;
        break;
      }
    }
    tickYm(used);
    sound_budget -= used;
    sound_clock += used;
  }
}

// Cycles of the idle loop passes skipped at loop pc (now: cycles since
// the chunk start). An idle pass repeats unchanged until an IRQ: the
// first one runs and gives the length, then the whole passes up to the
// chunk end are charged at once (at most one pass past it, carried like
// the overshoot). A pass may not cross the next YM timer IRQ, so that one
// lands on the same instruction; the command IRQ of the main CPUs lands up
// to one pass late (a pass is shorter than a slice).
uint32_t snkBoard::skipLoop(uint16_t pc, uint32_t chunk, uint32_t to_irq, uint32_t now) {
  const uint32_t clock = sound_clock + now;
  if (pc != loop_at || !soundLoopIdle(pc)) {
    loop_at = pc;
    loop_pass = 0;
    loop_mark = NO_MARK;
    return 0;
  }
  if (!loop_pass) {
    if (loop_mark != NO_MARK) {
      loop_pass = clock - loop_mark;
    }
    loop_mark = clock;
    if (!loop_pass) {
      return 0;
    }
  }

  const uint32_t passes = (chunk - now + loop_pass - 1) / loop_pass;
  const uint32_t fit = (to_irq - now) / loop_pass;
  return (passes < fit ? passes : fit) * loop_pass;
}

// all chips into one stream; render() takes the writes up to the next
// mark, runSlices() marks as often as render() runs
void GAME_IRAM HAL_HOT_CODE snkBoard::renderAudio(int16_t *out, int n) {
  int32_t acc[AUDIO_CHUNK] = {};
  for (uint8_t i = 0; i < chips; i++) {
    synths[i].render(acc, n, OUT_RATE);
  }
  for (int i = 0; i < n; i++) {
    out[i] = audioClamp(acc[i] >> FM_SHIFT, AUDIO_MAX);
  }
}

void snkBoard::runSlices(int32_t main_cycles, int32_t sound_cycles) {
  for (uint8_t s = 0; s < SLICES; s++) {
    runCpu(CPU_A, main_cycles / SLICES);
    runCpu(CPU_B, main_cycles / SLICES);
    runSound(sound_cycles / SLICES);
    if (AUDIO_MARKS * (s + 1) / SLICES != AUDIO_MARKS * s / SLICES) {
      for (uint8_t i = 0; i < chips; i++) {
        synths[i].writeMark();
      }
    }
  }
  selectCpu(CPU_A, maps[CPU_A]);

  latchVideo();
  irq_pending[CPU_A] = true;
  irq_pending[CPU_B] = true;
}

// skip fully transparent chars (most of the text layer)
void snkBoard::markBlankChars(uint16_t count) {
  for (uint16_t c = 0; c < count; c++) {
    bool blank = true;
    for (int l = 0; l < 8; l++) {
      blank = blank && chars[c][l] == 0xffffffffu;
    }
    if (blank) {
      blank_chars[c >> 5] |= 1u << (c & 31);
    }
  }
}

// pen of a sprite line at pixel i along native y
static inline uint8_t spritePen(const uint32_t *line, int i) {
  return (line[i >> 3] >> ((i & 7) << 2)) & 15;
}

// color index (color + pen) of the topmost sprite pixel before sprite n at
// native column x, panel column u: a shadow over a shadow keeps the first
// one's color (MAME shadow_table maps a shadow color to itself)
uint8_t snkBoard::spriteUnder(uint8_t n, int x, int u) const {
  const int y = u + VISIBLE_Y0;
  while (n--) {
    const SpriteDraw &s = spr_list[n];
    const int sl = x - s.sx;
    const int i = y - s.sy;
    if (sl < 0 || sl >= s.size || i < 0 || i >= s.size) {
      continue;
    }
    const uint8_t pen = spritePen(s.gfx + s.size / 8 * sl, s.flip_y ? s.size - 1 - i : i);
    if (pen != SPR_CLEAR && pen != SPR_SHADOW) {
      return s.color + pen;
    }
  }
  return 0;
}

// pen 7 transparent, pen 6 darkens: the bg color's shadow, over a sprite
// the sprite color's (black without a table). covered: a bit per pixel
// drawn by a sprite; the sprite under a shadow is looked up only then
inline uint16_t snkBoard::shadeSprite(uint8_t n, int x, int u) const {
  return sprite_shadow ? sprite_shadow[spriteUnder(n, x, u)] : 0;
}

__attribute__((optimize("O2"))) void SNK_RENDER_HOT snkBoard::blitSprites(int x_top, uint8_t from, uint8_t to) {
  if (from == 0) {
    memset(covered, 0, sizeof(covered));
  }
  for (uint8_t n = from; n < to; n++) {
    const SpriteDraw &s = spr_list[n];
    if (s.sx > x_top || s.sx + s.size <= x_top - 7) {
      continue;
    }
    const unsigned short *colors = palette + s.color;
    const int words = s.size / 8;
    const int u0 = s.sy - VISIBLE_Y0;
    const int i0 = u0 < 0 ? -u0 : 0;
    const int i1 = u0 + s.size > WIDTH ? WIDTH - u0 : s.size;

    for (int l = 0; l < 8; l++) {
      const int x = x_top - l;
      const int sl = x - s.sx; // sprite line = native x inside
      if (sl < 0 || sl >= s.size) {
        continue;
      }
      const uint32_t *line = s.gfx + words * sl;
      uint16_t *dst = stripLine(l);
      uint32_t *cov = covered[l];
      int i = i0;
      while (i < i1) {
        // flipped: pixel i shows pen size - 1 - i, one at a time
        if (s.flip_y) {
          const uint8_t pen = spritePen(line, s.size - 1 - i);
          const int u = u0 + i++;
          if (pen == SPR_CLEAR) {
            continue;
          }
          if (pen == SPR_SHADOW) {
            dst[u] = (cov[u >> 5] >> (u & 31)) & 1 ? shadeSprite(n, x, u) : bg_shadow[bgIndex(x, u)];
            continue;
          }
          dst[u] = colors[pen];
          cov[u >> 5] |= 1u << (u & 31);
          continue;
        }

        const int end = (i | 7) + 1 < i1 ? (i | 7) + 1 : i1;
        uint32_t p = line[i >> 3] >> ((i & 7) << 2);
        if (p == SPR_CLEAR_WORD >> ((i & 7) << 2) && end == (i | 7) + 1) {
          i = end;
          continue;
        }
        for (; i < end; i++, p >>= 4) {
          const uint8_t pen = p & 15;
          if (pen == SPR_CLEAR) {
            continue;
          }
          const int u = u0 + i;
          if (pen == SPR_SHADOW) {
            dst[u] = (cov[u >> 5] >> (u & 31)) & 1 ? shadeSprite(n, x, u) : bg_shadow[bgIndex(x, u)];
            continue;
          }
          dst[u] = colors[pen];
          cov[u >> 5] |= 1u << (u & 31);
        }
      }
    }
  }
}

void SNK_RENDER_HOT snkBoard::uncover(int l, int u, int count) {
  uint32_t *cov = covered[l];
  for (int end = u + count; u < end; u++) {
    cov[u >> 5] &= ~(1u << (u & 31));
  }
}

// text, not scrolled: a strip is one char column (x_top & 7 == 7), char
// rows along the panel; columns 0, 1, 34, 35 are opaque (TILE_FORCE_LAYER0)
void GAME_IRAM HAL_HOT_CODE snkBoard::blitText(int x_top, const uint8_t *tx, const uint8_t (*edge)[TX_ROWS],
                                     uint16_t bank, uint16_t color_base, TextColor color) {
  const int col = x_top >> 3;
  const bool is_edge = col < 2 || col >= 34;
  const uint8_t *codes = is_edge ? edge[col < 2 ? col : col - 32] : tx + (col - 2) * TX_ROWS;

  for (int trow = 0; trow < TX_ROWS_SHOWN; trow++) {
    const uint16_t code = bank + codes[trow];
    if (!is_edge && (blank_chars[code >> 5] & (1u << (code & 31)))) {
      continue;
    }
    const uint16_t set = color == TX_COLOR_FROM_CODE ? (codes[trow] >> TX_COLOR_SHIFT) << 4 : 0;
    const unsigned short *colors = palette + color_base + set;
    for (int l = 0; l < 8; l++) {
      uint32_t pens = chars[code][(x_top - l) & 7];
      uint16_t *dst = stripLine(l) + 8 * trow;
      for (int i = 0; i < 8; i++, pens >>= 4) {
        if (is_edge || (pens & 15) != TX_CLEAR) {
          dst[i] = colors[pens & 15];
        }
      }
    }
  }
}

#endif
