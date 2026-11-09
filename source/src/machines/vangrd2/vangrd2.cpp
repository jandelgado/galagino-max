#include "../../catalog.h"
#ifdef GAME_VANGRD2

#include "vangrd2.h"
#include "vangrd2_rom_a.h"
#include "vangrd2_rom_b.h"
#include "vangrd2_rom_snd.h"
#include "vangrd2_chars.h"
#include "vangrd2_fg.h"
#include "vangrd2_bg.h"
#include "vangrd2_sp16.h"
#include "vangrd2_cmap.h"
#include "vangrd2_dipswitches.h"

#ifdef LED_PIN
// sound command of CPU A for an explosion (attract: bursts right after it)
static const uint8_t SFX_BOOM = 0x38;
static const uint8_t LED_BOOM_FRAMES = 16;
#endif

// CPU A and B 3.36 MHz, sound Z80 4 MHz per 60 Hz frame
static const int32_t MAIN_CYCLES = 3360000 / 60;
static const uint32_t SOUND_CLOCK = 4000000;
static const int32_t SOUND_CYCLES = SOUND_CLOCK / 60;
static const uint32_t SOUND_NMI_HZ = 244; // separate timer (MAME: schematics)

// CPU A (madcrash_cpuA_map): ROM 0000-7fff, sprites $C000, $D000-$F7FF
// (bg, share3, fg, share5, text) in one run
static const uint16_t A_ROM_END = 0x8000;
static const uint16_t A_SPR_START = 0xc000;
static const uint16_t A_SPR_END = 0xc800;
static const uint16_t A_RAM_START = 0xd000;
static const uint16_t A_RAM_END = 0xf800;
static const uint16_t A_VIDEO_REGS = 0xf800; // $F8xx-$FFxx, any low byte
// CPU B (madcrash_cpuB_map): ROM 0000-5fff, the region reads 0 up to $9FFF
static const uint16_t B_ROM_END = 0x6000;
static const uint16_t B_ZERO_END = 0xa000;
static const uint16_t B_FG_START = 0xc000;      // fg, share5, text
static const uint16_t B_FG_END = 0xd800;
static const uint16_t B_VIDEO_REGS = 0xd800;    // $D800-$DF00, low byte 0
static const uint16_t B_VIDEO_END = 0xe000;
static const uint16_t B_SPR_START = 0xe000;
static const uint16_t B_SPR_END = 0xe800;
static const uint16_t B_BG_START = 0xf000;      // bg, share3
static const uint16_t RAM_PAGE = 0x800;

// sound CPU (MAME marvins_sound_map)
static const uint16_t SOUND_ROM_END = 0x4000;
static const uint16_t SOUND_RAM_START = 0xe000;
static const uint16_t SOUND_RAM_END = 0xe800;
static const uint16_t SOUND_LATCH = 0x4000;
static const uint16_t SOUND_NMI_ACK = 0xa000;
static const uint16_t AY1 = 0x8000;
static const uint16_t WAVE_START = 0x8002;
static const uint16_t AY2 = 0x8008;

// Sound routine $09AB, 2/5 of the sound CPU's instructions: the first
// set bit of C request bytes at DE (bit 0 first), each bit owning a word
// of the table at HL; C, DE, HL from (IX+0..4). Found: carry, HL = DE =
// the word. Run natively (soundScan()), cycles of the ROM code:
//   ld c,(ix+0) .. ld h,(ix+4) / L1: ld a,(de) / ld b,8 / L2: rrca /
//   jr c,F / inc hl / inc hl / djnz L2 / inc de / dec c / jr nz,L1 /
//   or a / jr R / F: ld e,(hl) / inc hl / ld d,(hl) / ld l,e / ld h,d /
//   scf / R: ret
static const uint16_t SCAN_PC = 0x09ab;
static const int32_t CYC_SCAN_ARGS = 5 * 19; // ld r,(ix+d)
static const int32_t CYC_SCAN_BYTE = 7 + 7;  // ld a,(de) / ld b,8
static const int32_t CYC_SCAN_BIT = 4 + 7;   // rrca / jr c not taken
static const int32_t CYC_SCAN_NEXT = 6 + 6;  // inc hl / inc hl
static const int32_t CYC_SCAN_DJNZ = 13;     // taken
static const int32_t CYC_SCAN_END = 8 + 6 + 4; // djnz not taken / inc de / dec c
static const int32_t CYC_SCAN_JR = 12;       // jr nz taken (next byte)
static const int32_t CYC_SCAN_NONE = 7 + 4 + 12; // jr nz not taken / or a / jr
static const int32_t CYC_SCAN_FOUND = 4 + 12 + 7 + 6 + 7 + 4 + 4 + 4; // rrca / jr c .. scf
static const int32_t CYC_RET = 10;

// video registers by address bits 10..8 (MAME snk_*_scroll*_w)
enum VideoReg : uint8_t { BG_Y, BG_X, SPLIT, SCROLL_MSB, SP_Y, SP_X, FG_Y, FG_X };
// SCROLL_MSB (marvins_scroll_msb_w): x bit 8 of bg, fg, sprites
static const uint8_t MSB_BG_X8 = 0x04;
static const uint8_t MSB_FG_X8 = 0x02;
static const uint8_t MSB_SP_X8 = 0x01;
// $C8xx (marvins_palette_bank_w): bg offset b6-4, fg offset b2-0 (x 16)
static const uint8_t PAL_BG = 0x70;
static const uint8_t PAL_FG = 0x07;

// IN1, active low (MAME INPUT_PORTS vangrd2)
static const uint8_t STICK_UP = 0x01;
static const uint8_t STICK_DOWN = 0x02;
static const uint8_t STICK_LEFT = 0x04;
static const uint8_t STICK_RIGHT = 0x08;
static const uint8_t IN1_BUTTON2 = 0x10;
static const uint8_t IN1_BUTTON1 = 0x20;

// video (MAME snk_v.cpp marvins): bg and fg 64x32 tiles of 8x8, SCAN_COLS,
// one byte (code) each; scrolldx 15, scrolldy 8 against the visible area
static const int MAP_DX = 15;
static const uint16_t MAP_X_WRAP = 0x1ff;
static const uint16_t FG_PALETTE = 0x080;
static const uint16_t BG_PALETTE = 0x100;
static const uint16_t TX_PALETTE = 0x180;
static const uint16_t SHADOW_BASE = 0x080; // bg_shadow[0]: color 0x080
static const uint8_t FG_CLEAR = 15;
static const uint16_t TX_EDGE = 0x400; // text RAM page 2
// sprites (marvins_draw_sprites): 16 x 16, 8 pens per color from 0x000
static const int SPR_SIZE = 16;
static const int SPR_DX = 301 - 15;
static const int SPR_DY = 8;
static const uint8_t SPR_X8 = 0x80;    // attr: x bit 8
static const uint8_t SPR_FLIP_Y = 0x20;
static const uint8_t SPR_COLOR = 0x0f;

// Wait loops for the vblank IRQ (attract: A 45 % + 27 %, B 98 % of their
// fetches); no cycle timers on A and B: their slice ends.
//   A $009B: inc de / bit 0,($F461) / jr nz,$009B
//            (main loop: set bit 0, the IRQ handler clears it; DE counts
//            passes for the minimum at $F5C0, which nothing reads)
//   A $0E7B: ld de,($F465) / ld a,e / or d / jr nz,$0E7B
//            ($F465: frames to wait, counted down by the IRQ handler;
//            skipped while its low byte is not 0)
//   B $00E2: ei / jr $00E2
// Not skipped: A $442C (delay loop dec bc / ld a,b / or c / jr nz, title
// and demo pauses), the sound CPU (no wait loop: it scans its request
// bits every pass, soundScan()).
static const uint16_t A_MAIN_PC = 0x009b;
static const uint16_t A_MAIN_FLAG = 0xf461;
static const uint8_t A_MAIN_BUSY = 0x01;
static const uint16_t A_IDLE_PC = 0x0e7b;
static const uint16_t A_IDLE_FLAG = 0xf465;
static const uint8_t A_IDLE_BUSY = 0xff;
static const uint16_t B_IDLE_PC = 0x00e2;

vangrd2::vangrd2()
  : snkBoard(nullptr, nullptr, 0, A_ROM_END, B_ROM_END,
             {A_IDLE_PC, uint16_t(BG_RAM + A_IDLE_FLAG - A_RAM_START), A_IDLE_BUSY, WAKE_IRQ},
             {B_IDLE_PC, 0, IDLE_ALWAYS, WAKE_IRQ},
             {NO_IDLE, 0, 0, 0, 1, {NO_IDLE, NO_IDLE}}, SOUND_ROM_END,
             {A_MAIN_PC, uint16_t(BG_RAM + A_MAIN_FLAG - A_RAM_START), A_MAIN_BUSY, WAKE_IRQ}),
    vangrd2_rom_a(vangrd2_rom_a_blob),
    vangrd2_rom_b(vangrd2_rom_b_blob),
    vangrd2_rom_snd(vangrd2_rom_snd_blob),
    vangrd2_chars(vangrd2_chars_blob),
    vangrd2_fg(vangrd2_fg_blob),
    vangrd2_bg(vangrd2_bg_blob),
    vangrd2_sp16(vangrd2_sp16_blob),
    vangrd2_palette(vangrd2_palette_blob),
    vangrd2_sprite_shadow(vangrd2_sprite_shadow_blob),
    vangrd2_bg_shadow(vangrd2_bg_shadow_blob) {
  rom_a = vangrd2_rom_a.data();
  rom_b = vangrd2_rom_b.data();
  rom_snd = vangrd2_rom_snd.data();
  chars = vangrd2_chars.data();
  fg_tiles = vangrd2_fg.data();
  bg_tiles = vangrd2_bg.data();
  sp16_gfx = vangrd2_sp16.data();
  palette = vangrd2_palette.data();
  bg_shadow = vangrd2_bg_shadow.data();
  sprite_shadow = vangrd2_sprite_shadow.data();
  markBlankChars(vangrd2_chars.size());

  for (uint16_t c = 0; c < vangrd2_fg.size(); c++) {
    bool blank = true;
    for (int l = 0; l < 8; l++) {
      blank = blank && fg_tiles[c][l] == 0xffffffffu;
    }
    if (blank) {
      blank_fg[c >> 5] |= 1u << (c & 31);
    }
  }
}

void vangrd2::reset() {
  machineBase::reset();
  bg_x = fg_x = sp_x = 0;
  bg_y = fg_y = sp_y = 0;
  split = 0;
  pal_bank = 0;
  memset(ay_addr, 0, sizeof(ay_addr));
  snd_nmi_line = false;
  snd_ei = false;
  snd_tick = 0;
  snd_budget = 0;
  wave.reset();
  resetBoard();
}

// IN1: stick and both buttons; FIRE: button 1, the action key: button 2
uint8_t vangrd2::readIn1(unsigned keys) {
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

// CPU A: ROM, sprite RAM and $D000-$F7FF (bg, share3, fg, share5, text);
// CPU B: ROM, fg / share5 / text, sprite and bg / share3 RAM; sound CPU:
// ROM and RAM. The rest is left for ioRead / ioWrite.
void vangrd2::start() {
  Z80Map &a = maps[CPU_A];
  a.mapRead(0x0000, A_ROM_END - 1, rom_a);
  a.mapRead(A_SPR_START, A_SPR_END - 1, memory + SPR_RAM);
  a.mapWrite(A_SPR_START, A_SPR_END - 1, memory + SPR_RAM);
  a.mapRead(A_RAM_START, A_RAM_END - 1, memory + BG_RAM);
  a.mapWrite(A_RAM_START, A_RAM_END - 1, memory + BG_RAM);

  Z80Map &b = maps[CPU_B];
  b.mapRead(0x0000, B_ROM_END - 1, rom_b);
  b.mapRead(B_FG_START, B_FG_END - 1, memory + FG_RAM);
  b.mapWrite(B_FG_START, B_FG_END - 1, memory + FG_RAM);
  b.mapRead(B_SPR_START, B_SPR_END - 1, memory + SPR_RAM);
  b.mapWrite(B_SPR_START, B_SPR_END - 1, memory + SPR_RAM);
  b.mapRead(B_BG_START, 0xffff, memory + BG_RAM);
  b.mapWrite(B_BG_START, 0xffff, memory + BG_RAM);

  Z80Map &sound = maps[CPU_SOUND];
  sound.mapRead(0x0000, SOUND_ROM_END - 1, rom_snd);
  sound.mapRead(SOUND_RAM_START, SOUND_RAM_END - 1, memory + SOUND_RAM);
  sound.mapWrite(SOUND_RAM_START, SOUND_RAM_END - 1, memory + SOUND_RAM);

  selectCpu(CPU_A, maps[CPU_A]);
}

unsigned char vangrd2::ioRead(unsigned short Addr) {
  if (current_cpu == CPU_SOUND) {
    return rdSound(Addr);
  }
  if (current_cpu == CPU_A) {
    return rdA(Addr);
  }

  // CPU B
  if (Addr < B_ZERO_END) {
    return 0;
  }
  return IN_IDLE;
}

void vangrd2::ioWrite(unsigned short Addr, unsigned char Value) {
  if (current_cpu == CPU_SOUND) {
    wrSound(Addr, Value);
    return;
  }
  if (current_cpu == CPU_A) {
    wrA(Addr, Value);
    return;
  }

  // CPU B
  if (Addr >= B_VIDEO_REGS && Addr < B_VIDEO_END && !(Addr & 0xff)) {
    wrVideo((Addr >> 8) & 7, Value);
    return;
  }
  if (Addr == 0x8700) {
    ackNmi(CPU_B);
  }
}

// CPU A $8000-$87FF: ports
uint8_t vangrd2::rdA(uint16_t Addr) {
  switch (Addr) {
    case 0x8000:
      return readIn0();
    case 0x8100:
      return readIn1(input->buttons_get());
    case 0x8400:
      return VANGRD2_DIP_1;
    case 0x8500:
      return VANGRD2_DIP_2 |
             (input->demoSoundsOff() ? VANGRD2_DIP_DEMO_SOUNDS_OFF : VANGRD2_DIP_DEMO_SOUNDS_ON);
    case 0x8700:
      assertNmi(CPU_B);
      return IN_IDLE;
  }
  return IN_IDLE;
}

void vangrd2::wrA(uint16_t Addr, uint8_t Value) {
  if (Addr >= A_VIDEO_REGS) {
    wrVideo((Addr >> 8) & 7, Value);
    return;
  }
  if ((Addr & 0xff00) == 0xc800) {
    pal_bank = Value;
    return;
  }
  switch (Addr) {
    case 0x8300:
#ifdef LED_PIN
      if (Value == SFX_BOOM) {
        led_boom = LED_BOOM_FRAMES;
      }
#endif
      soundCommand(Value);
      return;
    case 0x8700:
      ackNmi(CPU_A);
      return;
  }
  // $86xx flip screen: unused (flip DIP off)
}

void vangrd2::wrVideo(uint8_t reg, uint8_t Value) {
  switch (reg) {
    case BG_Y:
      bg_y = Value;
      return;
    case BG_X:
      bg_x = (bg_x & 0x100) | Value;
      return;
    case SPLIT:
      split = Value;
      return;
    case SCROLL_MSB:
      bg_x = (bg_x & 0xff) | ((Value & MSB_BG_X8) << 6);
      fg_x = (fg_x & 0xff) | ((Value & MSB_FG_X8) << 7);
      sp_x = (sp_x & 0xff) | ((Value & MSB_SP_X8) << 8);
      return;
    case SP_Y:
      sp_y = Value;
      return;
    case SP_X:
      sp_x = (sp_x & 0x100) | Value;
      return;
    case FG_Y:
      fg_y = Value;
      return;
    case FG_X:
      fg_x = (fg_x & 0x100) | Value;
      return;
  }
}

// MAME marvins: $4000 reads the latch (pending and IRQ0 drop), $A000 acks
// the timer NMI
uint8_t vangrd2::rdSound(uint16_t Addr) {
  switch (Addr) {
    case SOUND_LATCH:
      soundClear(SND_BUSY | SND_CMD);
      return sound_latch;
    case SOUND_NMI_ACK:
      snd_nmi_line = false;
      return IN_IDLE;
  }
  return IN_IDLE;
}

// $8000/1 AY1 address/data, $8002-$8007 SNK Wave, $8008/9 AY2
void vangrd2::wrSound(uint16_t Addr, uint8_t Value) {
  if (Addr >= WAVE_START && Addr < WAVE_START + SnkWave::REGS) {
    wave.write(Addr - WAVE_START, Value);
    return;
  }
  uint8_t chip;
  switch (Addr & ~1) {
    case AY1:
      chip = 0;
      break;
    case AY2:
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

// $09AB natively from the entry to its RET; flags as the ROM code leaves
// them (scf / or a, rrca, dec c). Atomic: an interrupt lands after it,
// up to ~1000 cycles late (the ROM code runs with interrupts on).
int32_t GAME_IRAM vangrd2::soundScan(Z80 &z) {
  const uint16_t ix = z.IX.W;
  uint8_t c = rdZ80(ix);
  uint16_t de = rdZ80(ix + 1) | rdZ80(ix + 2) << 8;
  uint16_t hl = rdZ80(ix + 3) | rdZ80(ix + 4) << 8;
  uint8_t a = z.AF.B.h, b = z.BC.B.h, f = z.AF.B.l;
  int32_t cycles = CYC_SCAN_ARGS;
  bool found = false;

  for (;;) {
    a = rdZ80(de);
    b = 8;
    cycles += CYC_SCAN_BYTE;
    for (;;) {
      const uint8_t carry = a & 1;
      a = (a >> 1) | (carry << 7);
      f = (f & ~(C_FLAG | N_FLAG | H_FLAG)) | carry;
      if (carry) {
        found = true;
        break;
      }
      hl += 2;
      cycles += CYC_SCAN_BIT + CYC_SCAN_NEXT;
      if (--b) {
        cycles += CYC_SCAN_DJNZ;
        continue;
      }
      break;
    }
    if (found) {
      break;
    }

    de++;
    c--;
    f = N_FLAG | (f & C_FLAG) | (c ? (c & 0x80 ? S_FLAG : 0) : Z_FLAG) | (c == 0x7f ? V_FLAG : 0) |
        ((c & 0x0f) == 0x0f ? H_FLAG : 0);
    cycles += CYC_SCAN_END;
    if (!c) {
      break;
    }
    cycles += CYC_SCAN_JR;
  }

  if (found) {
    const uint16_t handler = rdZ80(hl) | rdZ80(hl + 1) << 8;
    de = hl = handler;
    f = (f | C_FLAG) & ~(N_FLAG | H_FLAG);
    cycles += CYC_SCAN_FOUND;
  } else {
    uint8_t parity = a ^ (a >> 4);
    parity ^= parity >> 2;
    parity ^= parity >> 1;
    f = (a ? (a & 0x80 ? S_FLAG : 0) : Z_FLAG) | (parity & 1 ? 0 : P_FLAG);
    cycles += CYC_SCAN_NONE;
  }

  z.AF.B.h = a;
  z.AF.B.l = f;
  z.BC.B.h = b;
  z.BC.B.l = c;
  z.DE.W = de;
  z.HL.W = hl;
  z.PC.W = rdZ80(z.SP.W) | rdZ80(z.SP.W + 1) << 8;
  z.SP.W += 2;
  return cycles + CYC_RET;
}

// One slice of the sound CPU: IRQ0 per command held until taken
// (HOLD_LINE) or the latch read; NMI on each tick of the 244 Hz timer
// while its line is low (acked by a read)
void GAME_IRAM vangrd2::runSound(int32_t cycles) {
  selectCpu(CPU_SOUND, maps[CPU_SOUND]);
  Z80 &z = cpu[CPU_SOUND];
  snd_budget += cycles;
  while (snd_budget > 0) {
    // no IRQ right after EI: StepZ80 sets IFF1 at once, a Z80 waits one opcode
    if ((sound_status & SND_CMD) && (z.IFF & IFF_1) && !snd_ei) {
      soundClear(SND_CMD);
      IntZ80(&z, INT_RST38);
    }

    int32_t used;
    if (z.PC.W == SCAN_PC) {
      used = soundScan(z);
      snd_ei = false;
    } else {
      const uint8_t iff = z.IFF;
      used = stepCpu(z, snd_budget, rom_snd, SOUND_ROM_END);
      snd_ei = !(iff & IFF_1) && (z.IFF & IFF_1);
    }
    snd_budget -= used;

    snd_tick += used * SOUND_NMI_HZ;
    if (snd_tick < SOUND_CLOCK) {
      continue;
    }
    snd_tick -= SOUND_CLOCK;
    if (!snd_nmi_line) {
      snd_nmi_line = true;
      IntZ80(&z, INT_NMI);
    }
  }
}

void vangrd2::run_frame() {
  runSlices(MAIN_CYCLES, SOUND_CYCLES);
}

void SNK_RENDER_HOT vangrd2::renderAudio(int16_t *out, int n) {
  Ay8910::renderBank(ay, soundregs, out, n);
  wave.render(out, n);
  for (int i = 0; i < n; i++) {
    out[i] = audioClamp(out[i], AUDIO_MAX);
  }
}

// the visible window of a 64 x 32 map at scroll x, y
void vangrd2::latchLayer(Layer &l, uint16_t ram, uint16_t x, uint8_t y, uint8_t pal) const {
  const uint8_t col0 = ((x - MAP_DX) & MAP_X_WRAP) >> 3;
  const uint8_t row0 = y >> 3;
  const uint8_t first = MAP_ROWS - row0 < WIN_ROWS ? MAP_ROWS - row0 : WIN_ROWS;
  for (uint8_t c = 0; c < WIN_COLS; c++) {
    const uint8_t *col = memory + ram + MAP_ROWS * ((col0 + c) & (MAP_COLS - 1));
    memcpy(l.map[c], col + row0, first);
    memcpy(l.map[c] + first, col, WIN_ROWS - first);
  }
  l.x = x;
  l.y = y;
  l.col0 = col0;
  l.row0 = row0;
  l.pal = pal;
}

// the render input as the vblank IRQ sees it: only the visible windows
void vangrd2::latchVideo() {
  vblank.publish([this](VideoState &v) {
    memcpy(v.spr, memory + SPR_RAM, sizeof(v.spr));
    latchLayer(v.bg, BG_RAM, bg_x, bg_y, pal_bank & PAL_BG);
    latchLayer(v.fg, FG_RAM, fg_x, fg_y, (pal_bank & PAL_FG) << 4);

    const uint8_t *tx = memory + TX_RAM;
    memcpy(v.tx, tx, sizeof(v.tx));
    // page 2: columns 34, 35 at rows 0, 32; columns 0, 1 at rows 30, 31
    memcpy(v.tx_edge[0], tx + TX_EDGE + 30 * TX_ROWS, 2 * TX_ROWS);
    memcpy(v.tx_edge[2], tx + TX_EDGE, 2 * TX_ROWS);
    v.sp_x = sp_x;
    v.sp_y = sp_y;
    v.split = split;
  });
}

// MAME marvins_draw_sprites order (later on top), culled to the visible
// area; sprites [0, split / 4) go under the fg
void vangrd2::prepare_frame() {
  vblank.read(video);

  spr_count = 0;
  spr_under = 0;
  const uint8_t under = video.split >> 2;
  for (uint8_t n = 0; n < SPRITES; n++) {
    const uint8_t *s = video.spr[n];
    int sx = (video.sp_x + SPR_DX - s[2] + ((s[3] & SPR_X8) << 1)) & MAP_X_WRAP;
    int sy = (-video.sp_y - SPR_DY + s[0]) & 0xff;
    if (sx > 512 - SPR_SIZE) {
      sx -= 512;
    }
    if (sy > 256 - SPR_SIZE) {
      sy -= 256;
    }
    if (sx + SPR_SIZE <= 0 || sx >= NATIVE_W || sy + SPR_SIZE <= VISIBLE_Y0 || sy >= VISIBLE_Y0 + WIDTH) {
      continue;
    }

    SpriteDraw &d = spr_list[spr_count++];
    d.sx = sx;
    d.sy = sy;
    d.gfx = sp16_gfx[s[1]];
    d.color = 8 * (s[3] & SPR_COLOR);
    d.size = SPR_SIZE;
    d.flip_y = s[3] & SPR_FLIP_Y;
    if (n < under) {
      spr_under = spr_count;
    }
  }
}

// tile line (8 pens along native y) of a layer at native column x, plane row ty
static inline uint32_t layerLine(const uint8_t (*map)[28], const uint32_t (*tiles)[8], uint16_t sx,
                                 uint8_t col0, uint8_t row0, int x, int ty) {
  const uint16_t tx = (x + sx - MAP_DX) & MAP_X_WRAP;
  const uint8_t c = ((tx >> 3) - col0) & 63;
  const uint8_t r = (((ty & 0xff) >> 3) - row0) & 31;
  return tiles[map[c][r]][tx & 7];
}

// color index (from 0x080: bg_shadow) under panel column u of native
// column x: the fg where drawn and opaque, else the bg
uint8_t SNK_RENDER_HOT vangrd2::bgIndex(int x, int u) const {
  if (fg_drawn) {
    const Layer &f = video.fg;
    const int ty = f.y + u;
    const uint8_t pen = (layerLine(f.map, fg_tiles, f.x, f.col0, f.row0, x, ty) >> ((ty & 7) << 2)) & 15;
    if (pen != FG_CLEAR) {
      return FG_PALETTE - SHADOW_BASE + f.pal + pen;
    }
  }
  const Layer &b = video.bg;
  const int ty = b.y + u;
  const uint8_t pen = (layerLine(b.map, bg_tiles, b.x, b.col0, b.row0, x, ty) >> ((ty & 7) << 2)) & 15;
  return BG_PALETTE - SHADOW_BASE + b.pal + pen;
}

// One panel line = native column x of the 512 x 256 bg plane, walked along
// native y a tile (one word of 8 pens) at a time
__attribute__((optimize("O2"))) void SNK_RENDER_HOT vangrd2::blitBgLine(uint16_t *dst, int x) {
  const Layer &b = video.bg;
  const int px = (x + b.x - MAP_DX) & 7;
  const uint8_t c = ((((x + b.x - MAP_DX) & MAP_X_WRAP) >> 3) - b.col0) & (MAP_COLS - 1);
  const uint8_t *col = b.map[c];
  const unsigned short *colors = palette + BG_PALETTE + b.pal;
  int ty = b.y;
  for (int u = 0; u < WIDTH;) {
    const uint8_t r = ((((ty & 0xff) >> 3) - b.row0) & (MAP_ROWS - 1));
    const int i = ty & 7;
    uint32_t p = bg_tiles[col[r]][px] >> (i << 2);
    const int n = 8 - i < WIDTH - u ? 8 - i : WIDTH - u;
    for (int k = 0; k < n; k++, p >>= 4) {
      *dst++ = colors[p & 15];
    }
    u += n;
    ty += n;
  }
}

// fg line over strip line l: pen 15 transparent, blank tiles skipped; a
// pixel drawn over a lower sprite is no longer the sprite's (uncover)
__attribute__((optimize("O2"))) void SNK_RENDER_HOT vangrd2::blitFgLine(int l, int x) {
  const Layer &f = video.fg;
  uint16_t *dst = stripLine(l);
  const int px = (x + f.x - MAP_DX) & 7;
  const uint8_t c = ((((x + f.x - MAP_DX) & MAP_X_WRAP) >> 3) - f.col0) & (MAP_COLS - 1);
  const uint8_t *col = f.map[c];
  const unsigned short *colors = palette + FG_PALETTE + f.pal;
  int ty = f.y;
  for (int u = 0; u < WIDTH;) {
    const uint8_t r = ((((ty & 0xff) >> 3) - f.row0) & (MAP_ROWS - 1));
    const uint8_t code = col[r];
    const int i = ty & 7;
    const int n = 8 - i < WIDTH - u ? 8 - i : WIDTH - u;
    if (blank_fg[code >> 5] & (1u << (code & 31))) {
      u += n;
      ty += n;
      continue;
    }
    uint32_t p = fg_tiles[code][px] >> (i << 2);
    for (int k = 0; k < n; k++, p >>= 4) {
      if ((p & 15) == FG_CLEAR) {
        continue;
      }
      dst[u + k] = colors[p & 15];
      if (spr_under) {
        uncover(l, u + k, 1);
      }
    }
    u += n;
    ty += n;
  }
}

// layers bottom to top: bg, sprites under fg, fg, sprites, text; main.cpp
// zeroes the margins
void SNK_RENDER_HOT vangrd2::render_row(short row) {
  const int x_top = NATIVE_W - 1 - 8 * row; // native x of strip line 0
  for (int l = 0; l < 8; l++) {
    blitBgLine(stripLine(l), x_top - l);
  }
  fg_drawn = false;
  blitSprites(x_top, 0, spr_under);
  for (int l = 0; l < 8; l++) {
    blitFgLine(l, x_top - l);
  }
  fg_drawn = true;
  blitSprites(x_top, spr_under, spr_count);
  blitText(x_top, video.tx, video.tx_edge, 0, TX_PALETTE, TX_COLOR_FROM_CODE);
}

#ifdef LED_PIN
// logo colors: red letters, darker to the ends
static constexpr CRGB VANGRD2_LED_RED = CRGB(0x802000);
static constexpr CRGB VANGRD2_LED_SHADE = CRGB(0x601800);
static constexpr CRGB VANGRD2_LED_DARK = CRGB(0x401000);
static constexpr CRGB VANGRD2_LED_BOOM = CRGB(0xa56b13); // the letters' outline

const CRGB vangrd2::MENU_LEDS[NUM_LEDS] = {VANGRD2_LED_DARK, VANGRD2_LED_SHADE, VANGRD2_LED_RED, VANGRD2_LED_RED,
                                          VANGRD2_LED_RED, VANGRD2_LED_SHADE, VANGRD2_LED_DARK};

// menu colors; an explosion flashes orange and fades
void vangrd2::gameLeds(CRGB *leds) {
  ledShow(leds, MENU_LEDS);
  if (!led_boom) {
    return;
  }
  const uint8_t left = --led_boom;
  for (int i = 0; i < NUM_LEDS; i++) {
    nblend(leds[i], VANGRD2_LED_BOOM, left * 16);
  }
}
#endif

#endif // GAME_VANGRD2
