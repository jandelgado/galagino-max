#include "../../catalog.h"
#ifdef GAME_HAL21

#include "hal21.h"
#include "hal21_rom_a.h"
#include "hal21_rom_b.h"
#include "hal21_rom_snd.h"
#include "hal21_chars.h"
#include "hal21_bg.h"
#include "hal21_sp16.h"
#include "hal21_cmap.h"
#include "hal21_dipswitches.h"

#ifdef LED_PIN
// sound command of CPU A, sent when button 2 is pressed (host play test;
// button 1 sends 0x2e)
static const uint8_t SFX_BOMB = 0x30;
static const uint8_t LED_BOMB_FRAMES = 12;
#endif

// CPU A and B 3.35 MHz, sound Z80 4 MHz per 60 Hz frame
static const int32_t MAIN_CYCLES = 3350000 / 60;
static const uint32_t SOUND_CLOCK = 4000000;
static const int32_t SOUND_CYCLES = SOUND_CLOCK / 60;
static const uint32_t SOUND_IRQ_HZ = 220; // periodic IRQ0 (MAME: music tempo, hand tuned)

// CPU A: ROM 0000-7fff, $E000-$FFFF is memory[] 0..$1FFF
static const uint16_t A_ROM_END = 0x8000;
static const uint16_t A_RAM_START = 0xe000;
// CPU B: ROM 0000-9fff, sprites $C000, bg $D000, text $E800
static const uint16_t B_ROM_END = 0xa000;
static const uint16_t B_SPR_START = 0xc000;
static const uint16_t B_SPR_END = 0xc800;
static const uint16_t B_BG_START = 0xd000;
static const uint16_t B_BG_END = 0xe000;
static const uint16_t B_TX_START = 0xe800;
static const uint16_t B_TX_END = 0xf000;
static const uint16_t RAM_PAGE = 0x800;

// sound CPU (MAME hal21_sound_map)
static const uint16_t SOUND_ROM_END = 0x4000;
static const uint16_t SOUND_RAM_START = 0x8000;
static const uint16_t SOUND_RAM_END = 0x8800;

// $D300 scroll bit 8 of bg and sprites (MAME jcross_scroll_msb_w)
static const uint8_t MSB_BG_Y8 = 0x10;
static const uint8_t MSB_SP_Y8 = 0x08;
static const uint8_t MSB_BG_X8 = 0x02;
static const uint8_t MSB_SP_X8 = 0x01;
// $C600 (MAME hal21_flipscreen_w): b5 bg tile bank, b3-0 bg color ^ 8
static const uint8_t BG_ATTR_BANK = 0x20;
static const uint8_t BG_ATTR_COLOR = 0x0f;

// IN1, active low (MAME INPUT_PORTS hal21)
static const uint8_t STICK_UP = 0x01;
static const uint8_t STICK_DOWN = 0x02;
static const uint8_t STICK_LEFT = 0x04;
static const uint8_t STICK_RIGHT = 0x08;
static const uint8_t IN1_BUTTON1 = 0x10;
static const uint8_t IN1_BUTTON2 = 0x20;

// video (MAME snk_v.cpp jcross/hal21): bg 64x64 tiles of 8x8, SCAN_COLS,
// one byte (code) each; scrolldx 15, scrolldy 8 against the visible area
static const int BG_DX = 15;
static const uint16_t BG_WRAP = 0x1ff;
static const uint16_t BG_PALETTE = 0x080;
static const uint16_t TX_PALETTE = 0x180;
static const uint16_t TX_EDGE = 0x400; // text RAM page 2
// sprites (tnk3_draw_sprites): 16 x 16, 8 pens per color from 0x000
static const int SPR_SIZE = 16;
static const int SPR_DX = 301;
static const int SPR_DY = 7;
static const uint8_t SPR_X8 = 0x80;    // attr: x bit 8
static const uint8_t SPR_Y8 = 0x10;    // y bit 8
static const uint8_t SPR_FLIP_Y = 0x20;
static const uint8_t SPR_BANK = 0x40;  // code bit 8

// Wait loops for the vblank IRQ handler (A 49 %, B 63 % of their fetches
// in attract); no cycle timers on A and B: their slice ends.
//   A $0090: bit 7,(hl) / jr nz,$0090              hl = $FCE0
//   B $0132: ei / jr $0132                         (skipped at the jr)
// The sound CPU has no wait loop: its tasks yield to a round robin
// scheduler (CALL $0138) all the time, 3/4 of its instructions. runSound()
// runs the scheduler natively (soundSchedule()).
static const uint16_t A_IDLE_PC = 0x0090;
static const uint16_t A_IDLE_FLAG = 0xfce0;
static const uint8_t A_IDLE_BUSY = 0x80;
static const uint16_t B_IDLE_PC = 0x0133;

// sound task scheduler: entry, current task, yield type and argument
// pointer, task table of 12 entries (status, -, -, -, start, saved SP),
// status values, the idle task set up when no task is ready
static const uint16_t SCHED_PC = 0x0138;
static const uint16_t SCHED_TASK = 0x8000;
static const uint16_t SCHED_TYPE = 0x8003;
static const uint16_t SCHED_ARG = 0x8004;
static const uint16_t TASK_FIRST = 0x8008;
static const uint16_t TASK_LAST = 0x8060;
static const uint8_t TASK_SIZE = 8;
static const uint8_t TASKS = 12;
static const uint8_t TASK_START = 4;
static const uint8_t TASK_SP = 6;
static const uint8_t TASK_RUNNING = 0x00;
static const uint8_t TASK_WAITING = 0x40;
static const uint8_t TASK_READY = 0x80;
static const uint16_t IDLE_TASK_PC = 0x0111;
static const uint16_t IDLE_TASK_SP = 0x8372;
// saved registers IY IX HL DE BC AF below the task's return address
static const uint8_t SAVED_REGS = 12;
// a yield is CALL $0138 / db type / dw arg: resumed 3 bytes on
static const uint8_t YIELD_ARGS = 3;
// type 1: start task (descriptor: dw entry, db status, db -, dw start,
// dw stack top; the entry's SP 14 below the top)
static const uint8_t SPAWN_SP = 14;
// cycles of the ROM code paths (MAME Z80 timings, checked by
// test_scheduler_matches_rom)
static const int32_t CYC_ENTRY = 332;     // $0138-$0170: save, decode type
static const int32_t CYC_ADVANCE = 186;   // CALL $039D: return address + 3
static const int32_t CYC_WAKE = 77;       // $01D4: wake the argument task
static const int32_t CYC_READY = 79;      // $01D4: argument 0, stay ready
static const int32_t CYC_JP = 10;         // type 6 $01D1, types 1 2 JP $0233
static const int32_t CYC_WAIT = 29;       // type 3 $01CA
static const int32_t CYC_SPAWN = 207;     // type 1 $0181
static const int32_t CYC_RESTART = 184;   // type 2 $01A7
static const int32_t CYC_SCAN = 24;       // $01EA
static const int32_t CYC_STEP = 80 + 29;  // $01F1-$0204 without the branches
static const int32_t CYC_NO_WRAP = 12;    // JR NC taken
static const int32_t CYC_WRAP = 7 + 14;   // LD IX,$8008
static const int32_t CYC_FOUND = 12 + 20; // JR Z taken, LD ($8000),IX
static const int32_t CYC_NEXT = 7 + 13;   // JR Z, DJNZ taken
static const int32_t CYC_LAST = 7 + 8;    // JR Z, DJNZ not taken
static const int32_t CYC_IDLE = 200;      // $020B: set up the idle task
static const int32_t CYC_RUN = 39;        // $0233: LD IX / status running
static const int32_t CYC_RESUME = 130;    // $023B: restore, RETI

hal21::hal21()
  : snkBoard(nullptr, nullptr, 0, A_ROM_END, B_ROM_END,
             {A_IDLE_PC, uint16_t(A_IDLE_FLAG - A_RAM_START), A_IDLE_BUSY},
             {B_IDLE_PC, 0, IDLE_ALWAYS}, {NO_IDLE, 0, 0, 1, {NO_IDLE, NO_IDLE}}, SOUND_ROM_END),
    hal21_rom_a(hal21_rom_a_blob),
    hal21_rom_b(hal21_rom_b_blob),
    hal21_rom_snd(hal21_rom_snd_blob),
    hal21_chars(hal21_chars_blob),
    hal21_bg(hal21_bg_blob),
    hal21_sp16(hal21_sp16_blob),
    hal21_palette(hal21_palette_blob),
    hal21_sprite_shadow(hal21_sprite_shadow_blob),
    hal21_bg_shadow(hal21_bg_shadow_blob) {
  rom_a = hal21_rom_a.data();
  cur_rom = rom_a;
  rom_b = hal21_rom_b.data();
  rom_snd = hal21_rom_snd.data();
  chars = hal21_chars.data();
  bg_tiles = hal21_bg.data();
  sp16_gfx = hal21_sp16.data();
  palette = hal21_palette.data();
  bg_shadow = hal21_bg_shadow.data();
  sprite_shadow = hal21_sprite_shadow.data();
  markBlankChars(hal21_chars.size());
}

void hal21::reset() {
  machineBase::reset();
  bg_x = bg_y = 0;
  sp_x = sp_y = 0;
  bg_bank = 0;
  bg_color = 0;
  memset(ay_addr, 0, sizeof(ay_addr));
  snd_nmi_line = false;
  snd_irq = false;
  snd_ei = false;
  snd_tick = 0;
  snd_budget = 0;
  resetBoard();
}

// IN1: stick and both buttons; FIRE: button 1, the action key: button 2
uint8_t hal21::readIn1(unsigned keys) {
  uint8_t v = IN_IDLE;
  if (keys & BUTTON_UP) {
    v &= ~STICK_UP;
  }
  if (keys & BUTTON_DOWN) {
    v &= ~STICK_DOWN;
  }
  if (keys & BUTTON_LEFT) {
    v &= ~STICK_LEFT;
  }
  if (keys & BUTTON_RIGHT) {
    v &= ~STICK_RIGHT;
  }
  if (keys & (BUTTON_FIRE | BUTTON_L1)) {
    v &= ~IN1_BUTTON1;
  }
  if (keys & (ACTION_KEY | BUTTON_B | BUTTON_R1)) {
    v &= ~IN1_BUTTON2;
  }
  return v;
}

unsigned char GAME_IRAM HAL_HOT_CODE hal21::opZ80(unsigned short Addr) {
  const uint16_t end = current_cpu == CPU_SOUND ? SOUND_ROM_END : current_cpu == CPU_A ? A_ROM_END : B_ROM_END;
  if (Addr < end) {
    return cur_rom[Addr];
  }
  return rdZ80(Addr);
}

unsigned char GAME_IRAM HAL_HOT_CODE hal21::rdZ80(unsigned short Addr) {
  if (current_cpu == CPU_SOUND) {
    return rdSound(Addr);
  }

  if (current_cpu == CPU_A) {
    if (Addr < A_ROM_END) {
      return rom_a[Addr];
    }
    return Addr >= A_RAM_START ? memory[Addr - A_RAM_START] : rdA(Addr);
  }

  // CPU B
  if (Addr < B_ROM_END) {
    return rom_b[Addr];
  }
  if (Addr >= B_SPR_START && Addr < B_SPR_END) {
    return memory[SPR_RAM + Addr - B_SPR_START];
  }
  if (Addr >= B_BG_START && Addr < B_BG_END) {
    return memory[BG_RAM + Addr - B_BG_START];
  }
  if (Addr >= B_TX_START && Addr < B_TX_END) {
    return memory[TX_RAM + Addr - B_TX_START];
  }
  return IN_IDLE;
}

void GAME_IRAM HAL_HOT_CODE hal21::wrZ80(unsigned short Addr, unsigned char Value) {
  if (current_cpu == CPU_SOUND) {
    wrSound(Addr, Value);
    return;
  }

  if (current_cpu == CPU_A) {
    if (Addr >= A_RAM_START) {
      memory[Addr - A_RAM_START] = Value;
      return;
    }
    wrA(Addr, Value);
    return;
  }

  // CPU B
  if (Addr >= B_SPR_START && Addr < B_SPR_END) {
    memory[SPR_RAM + Addr - B_SPR_START] = Value;
    return;
  }
  if (Addr >= B_BG_START && Addr < B_BG_END) {
    memory[BG_RAM + Addr - B_BG_START] = Value;
    return;
  }
  if (Addr >= B_TX_START && Addr < B_TX_END) {
    memory[TX_RAM + Addr - B_TX_START] = Value;
    return;
  }
  if (Addr == 0xa000) {
    ackNmi(CPU_B);
  }
}

// CPU A $8000-$DFFF: ports
uint8_t hal21::rdA(uint16_t Addr) {
  switch (Addr) {
    case 0xc000:
      return readIn0();
    case 0xc100:
      return readIn1(input->buttons_get());
    case 0xc400:
      return HAL21_DIP_1;
    case 0xc500:
      return HAL21_DIP_2 |
             (input->demoSoundsOff() ? HAL21_DIP_DEMO_SOUNDS_OFF : HAL21_DIP_DEMO_SOUNDS_ON);
    case 0xc700:
      assertNmi(CPU_B);
      return IN_IDLE;
  }
  return IN_IDLE;
}

void hal21::wrA(uint16_t Addr, uint8_t Value) {
  switch (Addr) {
    case 0xc300:
#ifdef LED_PIN
      if (Value == SFX_BOMB) {
        led_bomb = LED_BOMB_FRAMES;
      }
#endif
      soundCommand(Value);
      return;
    case 0xc600:
      // b7 flip: unused (flip DIP off)
      bg_bank = (Value & BG_ATTR_BANK) << 3;
      bg_color = (Value & BG_ATTR_COLOR) ^ 8;
      return;
    case 0xc700:
      ackNmi(CPU_A);
      return;
    case 0xd300:
      bg_y = (bg_y & 0xff) | ((Value & MSB_BG_Y8) << 4);
      sp_y = (sp_y & 0xff) | ((Value & MSB_SP_Y8) << 5);
      bg_x = (bg_x & 0xff) | ((Value & MSB_BG_X8) << 7);
      sp_x = (sp_x & 0xff) | ((Value & MSB_SP_X8) << 8);
      return;
    case 0xd400:
      sp_y = (sp_y & 0x100) | Value;
      return;
    case 0xd500:
      sp_x = (sp_x & 0x100) | Value;
      return;
    case 0xd600:
      bg_y = (bg_y & 0x100) | Value;
      return;
    case 0xd700:
      bg_x = (bg_x & 0x100) | Value;
      return;
  }
}

// MAME sgladiat: a000 reads the latch and clears busy, c000 acks the
// command NMI
uint8_t GAME_IRAM hal21::rdSound(uint16_t Addr) {
  if (Addr < SOUND_ROM_END) {
    return rom_snd[Addr];
  }
  if (Addr >= SOUND_RAM_START && Addr < SOUND_RAM_END) {
    return memory[SOUND_RAM + Addr - SOUND_RAM_START];
  }
  switch (Addr) {
    case 0xa000:
      soundClear(SND_BUSY);
      return sound_latch;
    case 0xc000:
      soundClear(SND_CMD);
      return IN_IDLE;
  }
  return IN_IDLE;
}

// e000/e001 AY1 address/data, e008/e009 AY2; e002 unknown (MAME: ignored)
void GAME_IRAM hal21::wrSound(uint16_t Addr, uint8_t Value) {
  if (Addr >= SOUND_RAM_START && Addr < SOUND_RAM_END) {
    memory[SOUND_RAM + Addr - SOUND_RAM_START] = Value;
    return;
  }
  uint8_t chip;
  switch (Addr & ~1) {
    case 0xe000:
      chip = 0;
      break;
    case 0xe008:
      chip = 1;
      break;
    default:
      return;
  }
  if (!(Addr & 1)) {
    ay_addr[chip] = Value & (Ay8910::REG_COUNT - 1);
    return;
  }
  soundregs[chip * Ay8910::REG_COUNT + ay_addr[chip]] = Value;
}

uint16_t GAME_IRAM hal21::soundRd16(uint16_t addr) {
  return rdSound(addr) | rdSound(addr + 1) << 8;
}

void GAME_IRAM hal21::soundWr16(uint16_t addr, uint16_t value) {
  wrSound(addr, value);
  wrSound(addr + 1, value >> 8);
}

uint16_t GAME_IRAM hal21::soundPop(Z80 &z) {
  const uint16_t v = soundRd16(z.SP.W);
  z.SP.W += 2;
  return v;
}

void GAME_IRAM hal21::soundPush(Z80 &z, uint16_t value) {
  z.SP.W -= 2;
  soundWr16(z.SP.W, value);
}

// $039D: the task resumes past its yield arguments
void GAME_IRAM hal21::soundAdvance(uint16_t task) {
  const uint16_t ret = soundRd16(task + TASK_SP) + SAVED_REGS;
  soundWr16(ret, soundRd16(ret) + YIELD_ARGS);
}

// The task scheduler at $0138 natively, from the CALL to the RETI into the
// next task; returns the cycles of the ROM code. Atomic: an interrupt
// lands after it (the ROM code runs with interrupts on), up to ~1000
// cycles late. Its own stack writes below $87F0 are left out (no live
// data). Yield types: 1 start a task, 2 restart a task, 3 wait, else
// wake the argument task (0: stay ready); 1 and 2 resume the caller.
int32_t GAME_IRAM hal21::soundSchedule(Z80 &z) {
  soundPush(z, z.AF.W);
  soundPush(z, z.BC.W);
  soundPush(z, z.DE.W);
  soundPush(z, z.HL.W);
  soundPush(z, z.IX.W);
  soundPush(z, z.IY.W);
  uint16_t task = soundRd16(SCHED_TASK);
  soundWr16(task + TASK_SP, z.SP.W);
  const uint16_t at = soundRd16(z.SP.W + SAVED_REGS);
  const uint8_t type = rdSound(at);
  wrSound(SCHED_TYPE, type);
  soundWr16(SCHED_ARG, at + 1);
  const uint16_t arg = soundRd16(at + 1);
  int32_t cycles = CYC_ENTRY;

  bool scan = true;
  switch (type & 7) {
    case 1: {
      const uint16_t entry = soundRd16(arg);
      wrSound(entry, rdSound(arg + 2));
      wrSound(entry + 1, rdSound(arg + 3));
      wrSound(entry + TASK_START, rdSound(arg + TASK_START));
      wrSound(entry + TASK_START + 1, rdSound(arg + TASK_START + 1));
      soundWr16(entry + TASK_SP, soundRd16(arg + TASK_SP) - SPAWN_SP);
      cycles += CYC_SPAWN;
      scan = false;
      break;
    }
    case 2: {
      wrSound(arg, TASK_READY);
      const uint16_t ret = soundRd16(arg + TASK_SP) + SAVED_REGS;
      wrSound(ret, rdSound(arg + TASK_START));
      wrSound(ret + 1, rdSound(arg + TASK_START + 1));
      cycles += CYC_RESTART;
      scan = false;
      break;
    }
    case 3:
      wrSound(task, TASK_WAITING);
      cycles += CYC_WAIT;
      break;
    case 6:
      cycles += CYC_JP;
      // fall through
    default:
      if (arg) {
        wrSound(arg, TASK_READY);
        cycles += CYC_WAKE;
      } else {
        wrSound(task, TASK_READY);
        cycles += CYC_READY;
      }
      break;
  }
  if ((type & 7) != 3) {
    soundAdvance(task);
    cycles += CYC_ADVANCE;
  }

  bool run = true;
  if (!scan) {
    cycles += CYC_JP;
  } else {
    cycles += CYC_SCAN;
    bool found = false;
    for (uint8_t i = 0; i < TASKS && !found; i++) {
      task += TASK_SIZE;
      cycles += CYC_STEP;
      if (task > TASK_LAST) {
        task = TASK_FIRST;
        cycles += CYC_WRAP;
      } else {
        cycles += CYC_NO_WRAP;
      }
      found = rdSound(task) == TASK_READY;
      cycles += found ? CYC_FOUND : i + 1 < TASKS ? CYC_NEXT : CYC_LAST;
    }
    if (found) {
      soundWr16(SCHED_TASK, task);
    } else {
      task = TASK_FIRST;
      soundWr16(SCHED_TASK, task);
      soundWr16(task + TASK_START, IDLE_TASK_PC);
      soundWr16(task + TASK_SP, IDLE_TASK_SP);
      soundWr16(IDLE_TASK_SP + SAVED_REGS, IDLE_TASK_PC);
      cycles += CYC_IDLE;
      run = false;
    }
  }
  if (run) {
    wrSound(task, TASK_RUNNING);
    cycles += CYC_RUN;
  }

  z.SP.W = soundRd16(task + TASK_SP);
  z.IY.W = soundPop(z);
  z.IX.W = soundPop(z);
  z.HL.W = soundPop(z);
  z.DE.W = soundPop(z);
  z.BC.W = soundPop(z);
  z.AF.W = soundPop(z);
  // RETI
  z.IFF = (z.IFF & IFF_2) ? z.IFF | IFF_1 : z.IFF & ~IFF_1;
  z.PC.W = soundPop(z);
  return cycles + CYC_RESUME;
}

// One slice of the sound CPU: NMI on the rising edge of the command bit,
// IRQ0 every 1/220 s held until the CPU takes it (irq0_line_hold)
void GAME_IRAM hal21::runSound(int32_t cycles) {
  current_cpu = CPU_SOUND;
  cur_rom = rom_snd;
  Z80 &z = cpu[CPU_SOUND];
  snd_budget += cycles;
  while (snd_budget > 0) {
    const bool nmi = sound_status & SND_CMD;
    if (nmi && !snd_nmi_line) {
      IntZ80(&z, INT_NMI);
    }
    snd_nmi_line = nmi;
    // no IRQ right after EI: StepZ80 sets IFF1 at once, a Z80 waits one opcode
    if (snd_irq && (z.IFF & IFF_1) && !snd_ei) {
      snd_irq = false;
      IntZ80(&z, INT_RST38);
    }

    int32_t used;
    if (z.PC.W == SCHED_PC) {
      used = soundSchedule(z);
      snd_ei = false;
    } else {
      const uint8_t iff = z.IFF;
      used = stepCpu(z, snd_budget, rom_snd, SOUND_ROM_END);
      snd_ei = !(iff & IFF_1) && (z.IFF & IFF_1);
    }
    snd_budget -= used;
    snd_tick += used * SOUND_IRQ_HZ;
    if (snd_tick >= SOUND_CLOCK) {
      snd_tick -= SOUND_CLOCK;
      snd_irq = true;
    }
  }
}

void hal21::run_frame() {
  runSlices(MAIN_CYCLES, SOUND_CYCLES);
}

void SNK_RENDER_HOT hal21::renderAudio(int16_t *out, int n) {
  Ay8910::renderBank(ay, soundregs, out, n);
}

// the render input as the vblank IRQ sees it: only the visible bg window
void hal21::latchVideo() {
  vblank.publish([this](VideoState &v) {
    memcpy(v.spr, memory + SPR_RAM, sizeof(v.spr));

    const uint8_t col0 = ((bg_x - BG_DX) & BG_WRAP) >> 3;
    const uint8_t row0 = (bg_y & BG_WRAP) >> 3;
    for (uint8_t c = 0; c < BG_WIN_COLS; c++) {
      const uint8_t *col = memory + BG_RAM + BG_TILES * ((col0 + c) & (BG_TILES - 1));
      const uint8_t first = BG_TILES - row0 < BG_WIN_ROWS ? BG_TILES - row0 : BG_WIN_ROWS;
      memcpy(v.bg[c], col + row0, first);
      memcpy(v.bg[c] + first, col, BG_WIN_ROWS - first);
    }
    v.bg_col0 = col0;
    v.bg_row0 = row0;

    const uint8_t *tx = memory + TX_RAM;
    memcpy(v.tx, tx, sizeof(v.tx));
    // page 2: columns 34, 35 at rows 0, 32; columns 0, 1 at rows 30, 31
    memcpy(v.tx_edge[0], tx + TX_EDGE + 30 * TX_ROWS, 2 * TX_ROWS);
    memcpy(v.tx_edge[2], tx + TX_EDGE, 2 * TX_ROWS);
    v.bg_x = bg_x;
    v.bg_y = bg_y;
    v.sp_x = sp_x;
    v.sp_y = sp_y;
    v.bg_bank = bg_bank;
    v.bg_color = bg_color;
  });
}

// MAME tnk3_draw_sprites order (later on top), culled to the visible area
void hal21::prepare_frame() {
  vblank.read(video);

  spr_count = 0;
  for (uint8_t n = 0; n < SPRITES; n++) {
    const uint8_t *s = video.spr[n];
    int sx = (video.sp_x + SPR_DX - SPR_SIZE - s[2] + ((s[3] & SPR_X8) << 1)) & BG_WRAP;
    int sy = (-video.sp_y + SPR_DY - SPR_SIZE + s[0] + ((s[3] & SPR_Y8) << 4)) & BG_WRAP;
    if (sx > 512 - SPR_SIZE) {
      sx -= 512;
    }
    if (sy > 512 - SPR_SIZE) {
      sy -= 512;
    }
    if (sx + SPR_SIZE <= 0 || sx >= NATIVE_W || sy + SPR_SIZE <= VISIBLE_Y0 || sy >= VISIBLE_Y0 + WIDTH) {
      continue;
    }

    SpriteDraw &d = spr_list[spr_count++];
    d.sx = sx;
    d.sy = sy;
    d.gfx = sp16_gfx[s[1] | ((s[3] & SPR_BANK) << 2)];
    d.color = 8 * (s[3] & 0x0f);
    d.size = SPR_SIZE;
    d.flip_y = s[3] & SPR_FLIP_Y;
  }
}

// bg map code under native column x at bg plane row ty
__attribute__((always_inline)) inline const uint8_t *hal21::bgCell(int x, int ty) const {
  const uint16_t tx = (x + video.bg_x - BG_DX) & BG_WRAP;
  const uint8_t c = ((tx >> 3) - video.bg_col0) & (BG_TILES - 1);
  const uint8_t r = (((ty & BG_WRAP) >> 3) - video.bg_row0) & (BG_TILES - 1);
  return &video.bg[c][r];
}

// bg color index (color + pen, 0..255) under panel column u of native column x
uint8_t SNK_RENDER_HOT hal21::bgIndex(int x, int u) const {
  const int ty = video.bg_y + u;
  const uint16_t code = video.bg_bank + *bgCell(x, ty);
  const uint32_t line = bg_tiles[code][(x + video.bg_x - BG_DX) & 7];
  return (video.bg_color << 4) + ((line >> ((ty & 7) << 2)) & 15);
}

// One panel line = native column x of the 512 x 512 bg plane, walked along
// native y a tile (one word of 8 pens) at a time
__attribute__((optimize("O2"))) void SNK_RENDER_HOT hal21::blitBgLine(uint16_t *dst, int x) {
  const int px = (x + video.bg_x - BG_DX) & 7;
  const unsigned short *colors = palette + BG_PALETTE + (video.bg_color << 4);
  int ty = video.bg_y;
  for (int u = 0; u < WIDTH;) {
    const uint16_t code = video.bg_bank + *bgCell(x, ty);
    int i = ty & 7;
    uint32_t p = bg_tiles[code][px] >> (i << 2);
    const int n = 8 - i < WIDTH - u ? 8 - i : WIDTH - u;
    for (int k = 0; k < n; k++, p >>= 4) {
      *dst++ = colors[p & 15];
    }
    u += n;
    ty += n;
  }
}

// layers bottom to top: bg, sprites, text; main.cpp zeroes the margins
void SNK_RENDER_HOT hal21::render_row(short row) {
  const int x_top = NATIVE_W - 1 - 8 * row; // native x of strip line 0
  for (int l = 0; l < 8; l++) {
    blitBgLine(stripLine(l), x_top - l);
  }
  blitSprites(x_top);
  blitText(x_top, video.tx, video.tx_edge, 0, TX_PALETTE, TX_COLOR_FROM_CODE);
}

#ifdef LED_PIN
// logo color: red letters; darker shades of it towards the ends
static const CRGB HAL21_LED_FACE = CRGB(0xff0000);
static const CRGB HAL21_LED_SHADE = CRGB(0x800000);
static const CRGB HAL21_LED_DARK = CRGB(0x300000);
static const CRGB HAL21_LED_FLASH = CRGB(0xffffff);
static const int LED_CENTER = NUM_LEDS / 2;

void hal21::menuLeds(CRGB *leds) {
  static const CRGB menu_leds[NUM_LEDS] = {HAL21_LED_DARK, HAL21_LED_SHADE, HAL21_LED_FACE, HAL21_LED_FACE,
                                           HAL21_LED_FACE, HAL21_LED_SHADE, HAL21_LED_DARK};
  memcpy(leds, menu_leds, NUM_LEDS * sizeof(CRGB));
}

// menu colors; a bomb flashes white out from the center
void hal21::gameLeds(CRGB *leds) {
  menuLeds(leds);
  if (!led_bomb) {
    return;
  }
  const uint8_t left = --led_bomb;
  const int radius = (LED_BOMB_FRAMES - left) / 3;
  for (int i = 0; i < NUM_LEDS; i++) {
    if (abs(i - LED_CENTER) <= radius) {
      nblend(leds[i], HAL21_LED_FLASH, left * 20);
    }
  }
}
#endif

#endif // GAME_HAL21
