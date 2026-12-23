#include "../../catalog.h"
#if defined(GAME_ELEVATOR) || defined(GAME_JUNGLEH) || defined(GAME_ALPINE) || \
    defined(GAME_BIOATACK) || defined(GAME_SPACECR)

#include "elevator.h"
#ifdef GAME_ELEVATOR
#include "elevator_main_rom.h"
#include "elevator_sound_rom.h"
#include "elevator_gfx_rom.h"
#include "elevator_draw_order.h"
#endif
#include "../../emulation/z80_step.h"

// main 4 MHz, sound 3 MHz on cycle budgets, interleaved in slices of
// 40 / 30 cycles: instruction counts would detune DAC sample playback
static constexpr uint16_t SLICES = 1666;
static constexpr int32_t FRAME_CYCLES[2] = {4000000 / 60, 3000000 / 60};
static constexpr int32_t IRQ_ACK_CYCLES = 13;   // IM 1
static constexpr int32_t NMI_ACK_CYCLES = 11;
static constexpr int32_t DEC_CYCLES = 4;
static constexpr int32_t DELAY_PASS = DEC_CYCLES + 12;   // dec a, jr nz taken
// sound IRQ 12 MHz / (2*4*16*16*10*16) = 36.62 Hz: every 1.638 frames
static constexpr uint16_t SOUND_IRQ_SLICES = SLICES * 60 * 10000 / 366211;

static constexpr uint16_t BANK_ADDR = 0x6000;
static constexpr uint16_t BANK1_OFS = 0x8000;   // ic52 in elevator_main_rom
static constexpr uint16_t MAIN_ROM_END = 0x8000;
static constexpr uint16_t SOUND_ROM_END = 0x4000;   // 4000+: RAM, AYs, latch
static constexpr uint8_t BANK_SEL = 0x80;
// d600 video mode
static constexpr uint8_t MODE_SPR_PAGE = 0x04;   // sprite RAM d180 page
static constexpr uint8_t MODE_LAYER1 = 0x10;     // 0x20, 0x40: tilemaps 2, 3
static constexpr uint8_t MODE_SPRITES = 0x80;
static constexpr uint8_t MODE_FLIP_XY = 0x03;

// video geometry (MAME taitosj_v.cpp)
static constexpr uint8_t FIRST_ROW = 4, LAST_ROW = 32;  // panel strips of lines 16..239
static constexpr uint8_t VIS_TOP = 16;
static constexpr uint8_t CROP = (elevator::NATIVE_WIDTH - elevator::WIDTH) / 2; // 8 on 240
static constexpr uint16_t CHAR_BANK = 0x1800;           // gfx bank 1 in character RAM
static constexpr uint16_t PLANE = 0x800;                // bit planes, first byte = LSB
static constexpr uint8_t SPRITES = 32;
static constexpr uint8_t NO_SPRITE_FIRST = 0x10, NO_SPRITE_LAST = 0x17;
static constexpr uint8_t SPRITE_Y_BASE = 240;           // sy = 240 - RAM, off when >= 240
static constexpr uint8_t SPRITE_X_MIN = 3, SPRITE_X_MAX = 254;

// bit k of a plane byte -> bit 4k: 8 pixels of a character row as pens
static uint32_t spread[256];

static constexpr uint8_t AY_PORT_A = 14, AY_PORT_B = 15;
static constexpr uint8_t AY_SOUND_STATUS = 2;   // port A -> main CPU IN4 b4-7
static constexpr uint8_t AY_NMI_MASK = 3;       // port B b0: 1 masks the latch NMI
static constexpr uint8_t AY_DAC = 1;            // port A DAC data, port B DAC volume
static constexpr uint8_t SOUND_ON = 0x02;       // d50e b1, 0 mutes all chips (MAME)
// DAC full scale: MAME route 0.15 of AY#3's full output (3 voices x 15 x gain 8)
static constexpr int32_t DAC_FULL = 3 * 15 * 8 * 15 / 100;
static constexpr uint16_t SAMPLES_PER_FRAME = 24000 / 60;

// IN0 active low
static constexpr uint8_t IN0_LEFT = 0x01, IN0_RIGHT = 0x02, IN0_DOWN = 0x04, IN0_UP = 0x08;
static constexpr uint8_t IN0_SHOOT = 0x10, IN0_JUMP = 0x20;
// IN2 active low
static constexpr uint8_t IN2_COIN1 = 0x20, IN2_START1 = 0x40;
// IN3: coin 3 active high, rest active low
static constexpr uint8_t IN3_IDLE = 0xef;
static constexpr uint8_t IN4_IDLE = 0x0f;
// 8800/8801: no MCU on the bootleg (MAME fake_data_r / fake_status_r)
static constexpr uint8_t MCU_DATA = 0x00, MCU_STATUS = 0xff;
static constexpr uint8_t SOUND_FLAGS = 0x03, FLAG_LATCH = 0x08, FLAG_SEMA2 = 0x04;

// 4800/1 AY#1, 4802/3 AY#2, 4804-7 AY#3 (mirrored every 8 bytes)
static inline uint8_t soundChip(unsigned short Addr) {
  const uint8_t pair = (Addr & 7) >> 1;
  return pair < 2 ? 1 + pair : 3;
}

// Idle loops (ROM disassembly), left only through an interrupt handler
// that changes the polled flag: stepping them is wasted host time
// (profile: main 78 %, sound 93 % of all instructions).
// main, bank 0: 73f2 ld a,($80ab) / or a / jr nz,$73f2 (vblank IRQ clears)
// sound: 0164 ei / ld ix,$4000 / bit 0,(ix+0) / jp z,$01d8; 01d8 jp $0164
#ifdef GAME_ELEVATOR
static constexpr uint16_t ELEVATOR_MAIN_IDLE_PC = 0x73f2, ELEVATOR_MAIN_IDLE_FLAG = 0x00ab;
static constexpr uint16_t ELEVATOR_SOUND_IDLE_PC = 0x0164, ELEVATOR_SOUND_IDLE_FLAG = 0x0000;

elevator::elevator()
  : elevator(elevator_main_rom_blob, elevator_sound_rom_blob, elevator_gfx_rom_blob,
             elevator_draw_order_blob,
             Variant{ELEVATOR_MAIN_IDLE_PC, ELEVATOR_MAIN_IDLE_FLAG, 0, ELEVATOR_SOUND_IDLE_PC,
                     ELEVATOR_SOUND_IDLE_FLAG, 0x01, ELEVATOR_DSW1, ELEVATOR_DSW2, ELEVATOR_DSW3, ROT0,
                     JUMP_FIRE_UP, NO_COLLISION}) { }
#endif

elevator::elevator(const FlashAsset<unsigned char, COMPRESSED> &mainBlob,
                   const FlashAsset<unsigned char, COMPRESSED> &soundBlob,
                   const FlashAsset<unsigned char, COMPRESSED> &gfxBlob,
                   const FlashAsset<unsigned char, COMPRESSED> &orderBlob, const Variant &v)
  : elevator_main_rom(mainBlob), elevator_sound_rom(soundBlob), elevator_gfx_rom(gfxBlob),
    elevator_draw_order(orderBlob), variant(v), charram(Arena::alloc<uint8_t>(CHARRAM_SIZE)) {
  main_rom = elevator_main_rom.data();
  main_rom_size = elevator_main_rom.size();
  sound_rom = elevator_sound_rom.data();
  sound_rom_size = elevator_sound_rom.size();
  gfx_rom = elevator_gfx_rom.data();
  gfx_rom_size = elevator_gfx_rom.size();
  draw_order = elevator_draw_order.data();

  for (int b = 0; b < 256; b++) {
    uint32_t v = 0;
    for (int k = 0; k < 8; k++) {
      v |= (uint32_t)((b >> k) & 1) << (4 * k);
    }
    spread[b] = v;
  }
}

void elevator::reset() {
  machineBase::reset();
  memset(charram, 0, CHARRAM_SIZE);
  memset(scroll, 0, sizeof(scroll));
  memset(colorbank, 0, sizeof(colorbank));
  memset(ay_addr, 0, sizeof(ay_addr));
  memset(collision, 0, sizeof(collision));
  video_mode = priority = bank_ctrl = 0;
  gfx_ptr = 0;
  soundlatch = 0;
  latch_full = sema2 = nmi_line = nmi_pending = false;
  main_irq = sound_irq = false;
  sound_irq_slices = 0;
  cycles_run[MAIN_CPU] = cycles_run[SOUND_CPU] = 0;
  dac_acc = 0;
  dac_sample = dac_last = 0;
  dac_rd = dac_wr;
  updateNmi();
  updateDac();
  mapBank();
}

// Main CPU: ROM, RAM, video RAM and the write-only character RAM through
// the map; MCU, scroll, sprite and palette RAM (below a page) and I/O are
// left for ioRead / ioWrite. Sound CPU: ROM (whole pages) and RAM.
void elevator::start() {
  game_started = 1;

  Z80Map &main = maps[MAIN_CPU];
  main.mapRead(0x0000, BANK_ADDR - 1, main_rom);
  mapBank();
  main.mapRead(0x8000, 0x87ff, memory + RAM_OFS);
  main.mapWrite(0x8000, 0x87ff, memory + RAM_OFS);
  main.mapWrite(0x9000, 0xbfff, charram);
  main.mapRead(0xc000, 0xcfff, memory + VRAM_OFS);
  main.mapWrite(0xc000, 0xcfff, memory + VRAM_OFS);

  Z80Map &sound = maps[SOUND_CPU];
  const uint16_t rom_pages = sound_rom_size & ~(Z80Map::PAGE_BYTES - 1);
  if (rom_pages) {
    sound.mapRead(0x0000, rom_pages - 1, sound_rom);
  }
  sound.mapRead(0x4000, 0x43ff, memory + SND_RAM_OFS);
  sound.mapWrite(0x4000, 0x43ff, memory + SND_RAM_OFS);

  selectCpu(MAIN_CPU, maps[MAIN_CPU]);
}

// 6000-7fff: ROM in bank 0; bank 1 ROM ends at 7fff, reads 0 (ioRead) below
// it: ic52 at 7000-7fff (elevator, jungleh), 6000-7fff (spacecr), none (alpine)
void elevator::mapBank() {
  Z80Map &main = maps[MAIN_CPU];
  if (!(bank_ctrl & BANK_SEL)) {
    main.mapRead(BANK_ADDR, MAIN_ROM_END - 1, main_rom + BANK_ADDR);
    return;
  }
  const uint16_t bank1_rom = MAIN_ROM_END - (main_rom_size - BANK1_OFS);
  if (bank1_rom > BANK_ADDR) {
    main.unmap(BANK_ADDR, bank1_rom - 1);
  }
  if (bank1_rom < MAIN_ROM_END) {
    main.mapRead(bank1_rom, MAIN_ROM_END - 1, main_rom + BANK1_OFS);
  }
}

// ---- CPUs ----

unsigned char HAL_HOT_CODE elevator::ioRead(unsigned short Addr) {
  return current_cpu == MAIN_CPU ? rdMain(Addr) : rdSound(Addr);
}

void HAL_HOT_CODE elevator::ioWrite(unsigned short Addr, unsigned char Value) {
  if (current_cpu == MAIN_CPU) {
    wrMain(Addr, Value);
    return;
  }
  wrSound(Addr, Value);
}

unsigned char HAL_HOT_CODE elevator::rdMain(unsigned short Addr) {
  if (Addr < MAIN_ROM_END) {
    return 0;   // bank 1 without ROM: empty (all other ROM is mapped)
  }
  if (Addr >= 0x8800 && Addr < 0x9000) {
    return (Addr & 1) ? MCU_STATUS : MCU_DATA;
  }
  if (Addr < 0xd000) {
    return 0;   // character RAM is write only (RAM, video RAM are mapped)
  }
  if (Addr < 0xd100) {
    return memory[COLSCROLL_OFS + (Addr & 0xff)];
  }
  if (Addr < 0xd200) {
    return memory[SPR_OFS + (Addr & 0xff)];
  }
  if (Addr < 0xd300) {
    return memory[PAL_OFS + (Addr & 0x7f)];
  }
  if ((Addr & 0xff00) == 0xd400) {
    return rdIo(Addr & 0x0f);
  }
  return 0;   // write-only registers, e000-ffff empty
}

// d400-d4ff, mirrored every 16 bytes
unsigned char HAL_HOT_CODE elevator::rdIo(uint8_t reg) {
  switch (reg) {
    case 0x0: case 0x1: case 0x2: case 0x3:
      return collision[reg];
    case 0x4: case 0x5: case 0x6: case 0x7: {
      const uint8_t v = gfx_ptr < gfx_rom_size ? gfx_rom[gfx_ptr] : 0;
      gfx_ptr++;
      return v;
    }
    case 0x8: return in0();
    case 0x9: return in1();
    case 0xa: return variant.dsw1;
    case 0xb: return in2();
    case 0xc: return in3();
    case 0xd: return IN4_IDLE | (soundregs[16 * AY_SOUND_STATUS + AY_PORT_A] & 0xf0);
    case 0xf:
      if (ay_addr[0] == AY_PORT_A) {
        return variant.dsw2;
      }
      if (ay_addr[0] == AY_PORT_B) {
        return variant.dsw3;
      }
      return soundregs[ay_addr[0]];
  }
  return 0;
}

// FIRE shoots; with UP held, FIRE jumps instead (one GPIO action button).
// JUMP_NONE: FIRE is button 1 only.
uint8_t elevator::in0(void) {
  const unsigned int keys = input->buttons_get();
  const bool fire = keys & (BUTTON_FIRE | BUTTON_A);
  const bool up = keys & BUTTON_UP;
  uint8_t v = 0xff;

  if (keys & BUTTON_LEFT) { v &= ~IN0_LEFT; }
  if (keys & BUTTON_RIGHT) { v &= ~IN0_RIGHT; }
  if (keys & BUTTON_DOWN) { v &= ~IN0_DOWN; }
  if (up) { v &= ~IN0_UP; }
  if (variant.jump == JUMP_NONE) {
    if (fire) { v &= ~IN0_SHOOT; }
    return v;
  }
  if (fire && !up) { v &= ~IN0_SHOOT; }
  if ((fire && up) || (keys & BUTTON_B)) { v &= ~IN0_JUMP; }
  return v;
}

// IN1: player 2
uint8_t elevator::in1(void) {
  return 0xff;
}

// IN3: coin 3 active high (elevator, jungleh), not wired
uint8_t elevator::in3(void) {
  return IN3_IDLE;
}

uint8_t elevator::in2(void) {
  const unsigned int keys = input->buttons_get();
  uint8_t v = 0xff;
  if (keys & BUTTON_COIN) { v &= ~IN2_COIN1; }
  if (keys & BUTTON_START) { v &= ~IN2_START1; }
  return v;
}

void HAL_HOT_CODE elevator::wrMain(unsigned short Addr, unsigned char Value) {
  if (Addr < 0xd000) {
    return;   // ROM, MCU data / IRQ: no MCU (RAM, character and video RAM are mapped)
  }
  if (Addr < 0xd100) {
    memory[COLSCROLL_OFS + (Addr & 0xff)] = Value;
    return;
  }
  if (Addr < 0xd200) {
    memory[SPR_OFS + (Addr & 0xff)] = Value;
    return;
  }
  switch (Addr & 0xff00) {
    case 0xd200: memory[PAL_OFS + (Addr & 0x7f)] = Value; return;
    case 0xd300: priority = Value; return;
    case 0xd400:
      if ((Addr & 0x0f) == 0x0e) { ay_addr[0] = Value & 0x0f; }
      if ((Addr & 0x0f) == 0x0f) { soundregs[ay_addr[0]] = Value; }
      return;
    case 0xd500: wrIo(Addr & 0x0f, Value); return;
    case 0xd600: video_mode = Value; return;
  }
}

// d500-d5ff, mirrored every 16 bytes
void HAL_HOT_CODE elevator::wrIo(uint8_t reg, unsigned char Value) {
  switch (reg) {
    case 0x0: case 0x1: case 0x2: case 0x3: case 0x4: case 0x5:
      scroll[reg] = Value;
      return;
    case 0x6: case 0x7: colorbank[reg - 6] = Value; return;
    case 0x9: gfx_ptr = (gfx_ptr & 0xff00) | Value; return;
    case 0xa: gfx_ptr = (gfx_ptr & 0x00ff) | (Value << 8); return;
    case 0xb:
      soundlatch = Value;
      latch_full = true;
      updateNmi();
      return;
    case 0xc:
      sema2 = Value & 1;
      updateNmi();
      return;
    case 0xe:
      bank_ctrl = Value;
      mapBank();
      return;
    case 0x8:
      memset(collision, 0, sizeof(collision));
      return;
    case 0xf:
      wrProtection(Value);
      return;
  }
  // d watchdog: ignored
}

// d50f: PAL, ignored (alpine: protection latch)
void elevator::wrProtection(uint8_t) {
}

unsigned char HAL_HOT_CODE elevator::rdSound(unsigned short Addr) {
  if (Addr < SOUND_ROM_END) {
    return Addr < sound_rom_size ? sound_rom[Addr] : 0;   // a partly filled last page
  }
  if ((Addr & 0xf800) == 0x4800) {
    const uint8_t chip = soundChip(Addr);
    return soundregs[16 * chip + ay_addr[chip]];
  }
  if ((Addr & 0xf800) == 0x5000) {
    if (Addr & 1) {
      return SOUND_FLAGS | (latch_full ? FLAG_LATCH : 0) | (sema2 ? FLAG_SEMA2 : 0);
    }
    latch_full = false;
    updateNmi();
    return soundlatch;
  }
  return 0;
}

void HAL_HOT_CODE elevator::wrSound(unsigned short Addr, unsigned char Value) {
  // even address: register select
  if ((Addr & 0xf800) == 0x4800) {
    const uint8_t chip = soundChip(Addr);
    if (!(Addr & 1)) {
      ay_addr[chip] = Value & 0x0f;
      return;
    }
    soundregs[16 * chip + ay_addr[chip]] = Value;
    if (chip == AY_NMI_MASK && ay_addr[chip] == AY_PORT_B) {
      updateNmi();
    }
    if (chip == AY_DAC && ay_addr[chip] >= AY_PORT_A) {
      updateDac();
    }
    return;
  }

  if ((Addr & 0xf800) == 0x5000) {
    if (Addr & 1) {
      sema2 = false;
      updateNmi();
      return;
    }
    soundlatch &= 0x7f;
  }
}

// MAME taitosj_dacvol_ladder: inverted port B bits through 680k .. 4.7k,
// share of the full ladder in 1/256
static uint16_t dacVolume(uint8_t portB) {
  static const uint32_t SIEMENS[8] = {1470, 3030, 6667, 12195, 25641, 50000, 100000, 212766};  // 1e9 / R
  uint32_t on = 0, all = 0;
  for (uint8_t i = 0; i < 8; i++) {
    all += SIEMENS[i];
    if (!(portB & (1 << i))) {
      on += SIEMENS[i];
    }
  }
  return (uint16_t)((on * 256 + all / 2) / all);
}

// DAC 8 bit R2R between -volume and +volume (MAME DAC_INPUT_RANGE_HI/LO)
void elevator::updateDac(void) {
  const uint8_t *regs = &soundregs[16 * AY_DAC];
  const int32_t level = 2 * regs[AY_PORT_A] - 255;
  dac_sample = (int16_t)(level * dacVolume(regs[AY_PORT_B]) * DAC_FULL / (255 * 256));
}

// one 24 kHz DAC sample into the ring, dropped when the ring is full
void HAL_HOT_CODE elevator::pushDac(void) {
  const uint16_t next = (dac_wr + 1) & (DAC_RING - 1);
  if (next == dac_rd) {
    return;
  }
  dac_ring[dac_wr] = dac_sample;
  dac_wr = next;
}

void elevator::renderAudio(int16_t *out, int n) {
  if (!(bank_ctrl & SOUND_ON)) {
    memset(out, 0, n * sizeof(*out));
    dac_rd = dac_wr;
    return;
  }

  Ay8910::renderBank(ay, soundregs, out, n);
  for (int i = 0; i < n; i++) {
    if (dac_rd != dac_wr) {
      dac_last = dac_ring[dac_rd];
      dac_rd = (dac_rd + 1) & (DAC_RING - 1);
    }
    out[i] += dac_last;
  }
  audioClampAll(out, n, AUDIO_MAX);
}

// NMI = (latch full AND AY#3 port B b0 low) OR semaphore 2, rising edge
void HAL_HOT_CODE elevator::updateNmi(void) {
  const bool unmasked = !(soundregs[16 * AY_NMI_MASK + AY_PORT_B] & 1);
  const bool line = (latch_full && unmasked) || sema2;
  if (line && !nmi_line) {
    nmi_pending = true;
  }
  nmi_line = line;
}

// ---- Frame ----

// Idle loops (Variant): skipped while the flag is unchanged and no
// interrupt is pending: the CPU idles out the slice, as the loop would.
bool HAL_HOT_CODE elevator::isIdle(uint8_t c) {
  const Z80 &z = cpu[c];
  if (!z80IrqReady(z)) {
    return false;
  }
  if (c == MAIN_CPU) {
    if (!variant.mainIdlePc || z.PC.W != variant.mainIdlePc || main_irq) {
      return false;
    }
    if (z.PC.W >= BANK_ADDR && (bank_ctrl & BANK_SEL)) {
      return false;   // other code there
    }
    if (variant.mainIdleFlag == IRQ_ONLY) {
      return true;
    }
    const uint8_t *ram = &memory[RAM_OFS];
    const uint8_t flag = ram[variant.mainIdleFlag];
    if (!variant.mainIdleMask) {
      return flag;
    }
    if (!(flag & variant.mainIdleMask)) {
      return true;
    }
    if (!variant.mainIdleTasks) {
      return false;
    }
    for (const IdleTask *t = variant.mainIdleTasks; t->mask; t++) {
      if (ram[t->flag] & t->mask) {
        return false;
      }
    }
    return true;
  }
  return variant.soundIdlePc && z.PC.W == variant.soundIdlePc && !sound_irq && !nmi_pending &&
         !(memory[SND_RAM_OFS + variant.soundIdleFlag] & variant.soundIdleMask);
}

// one instruction, pending interrupts first (HOLD_LINE: kept until
// taken); returns its cycles.
int HAL_HOT_CODE elevator::stepCpu(uint8_t c) {
  selectCpu(c, maps[c]);
  Z80 &z = cpu[c];
  int32_t ack = 0;
  if (c == SOUND_CPU && nmi_pending) {
    nmi_pending = false;
    IntZ80(&z, INT_NMI);
    ack += NMI_ACK_CYCLES;
  }
  bool &irq = c == MAIN_CPU ? main_irq : sound_irq;
  if (irq && z80IrqReady(z)) {
    irq = false;
    IntZ80(&z, INT_RST38);
    ack += IRQ_ACK_CYCLES;
  }

  return ack + z80StepCycles(z);
}

// dec a / jr nz,-3 (sound ROMs: rst $28 and inline): the passes of this
// slice at once, same cycles, A and flags as stepped. The last pass (A = 1)
// and a slice end between the two instructions are stepped.
bool HAL_HOT_CODE elevator::skipSoundDelay(int32_t target) {
  Z80 &z = cpu[SOUND_CPU];
  const uint16_t pc = z.PC.W;
  if (pc + 2 >= sound_rom_size || sound_rom[pc] != 0x3d || sound_rom[pc + 1] != 0x20 ||
      sound_rom[pc + 2] != 0xfd || nmi_pending || (sound_irq && z80IrqReady(z)) ||
      (z.IFF & IFF_SHADOW)) {
    return false;
  }
  const int32_t left = (uint8_t)(z.AF.B.h - 1);
  int32_t passes = (target - cycles_run[SOUND_CPU] + DELAY_PASS - 1 - DEC_CYCLES) / DELAY_PASS;
  if (passes > left) {
    passes = left;
  }
  if (passes <= 0) {
    return false;
  }
  const uint8_t a = z.AF.B.h - passes;   // >= 1
  z.AF.B.h = a;
  z.AF.B.l = (z.AF.B.l & C_FLAG) | N_FLAG | (a & S_FLAG) | (a == 0x7f ? V_FLAG : 0) |
             ((a & 0x0f) == 0x0f ? H_FLAG : 0);
  cycles_run[SOUND_CPU] += passes * DELAY_PASS;
  return true;
}

// run CPU c up to cycle target of this frame, idle loops end the slice
void HAL_HOT_CODE elevator::runCpu(uint8_t c, int32_t target) {
  while (cycles_run[c] < target) {
    if (isIdle(c)) {
      cycles_run[c] = target;
      return;
    }
    if (c == SOUND_CPU && skipSoundDelay(target)) {
      continue;
    }
    cycles_run[c] += stepCpu(c);
  }
}

void HAL_HOT_CODE elevator::run_frame(void) {
  for (uint16_t s = 0; s < SLICES; s++) {
    runCpu(MAIN_CPU, FRAME_CYCLES[MAIN_CPU] * (s + 1) / SLICES);
    runCpu(SOUND_CPU, FRAME_CYCLES[SOUND_CPU] * (s + 1) / SLICES);

    dac_acc += SAMPLES_PER_FRAME;
    if (dac_acc >= SLICES) {
      dac_acc -= SLICES;
      pushDac();
    }
    if (++sound_irq_slices >= SOUND_IRQ_SLICES) {
      sound_irq_slices = 0;
      sound_irq = true;
    }
  }
  cycles_run[MAIN_CPU] -= FRAME_CYCLES[MAIN_CPU];
  cycles_run[SOUND_CPU] -= FRAME_CYCLES[SOUND_CPU];
  publishVideo();
  if (variant.collision == COLLISION) {
    checkCollision();
  }
  main_irq = true;
}

void elevator::publishVideo(void) {
  vblank.publish([this](VideoState &v) {
    memcpy(v.tilemap, &memory[TILEMAP_OFS], sizeof(v.tilemap));
    memcpy(v.colscroll, &memory[COLSCROLL_OFS], sizeof(v.colscroll));
    memcpy(v.spr, &memory[SPR_OFS + ((video_mode & MODE_SPR_PAGE) ? SPR_SIZE : 0)], sizeof(v.spr));
    memcpy(v.pal, &memory[PAL_OFS], sizeof(v.pal));
    memcpy(v.scroll, scroll, sizeof(v.scroll));
    memcpy(v.colorbank, colorbank, sizeof(v.colorbank));
    v.mode = video_mode;
    v.prio = priority;
  });
}

// ---- Video ----

// 3 bit gun from inverted RAM bits, MAME compute_resistor_weights()
// for 1k / 470 / 270 ohm
static const uint8_t GUN_LEVEL[8] = {0, 37, 79, 117, 138, 176, 218, 255};

// palette RAM pair: lo b0 = red bit 2, hi b7-6 red bits 1-0, b5-3 green,
// b2-0 blue (bit 2 first); RGB565 byte-swapped for SPI
uint16_t elevator::pen(uint8_t lo, uint8_t hi) {
  const uint8_t r = GUN_LEVEL[((~hi >> 6) & 1) | ((~hi >> 6) & 2) | ((~lo << 2) & 4)];
  const uint8_t g = GUN_LEVEL[(~hi >> 3) & 7];
  const uint8_t b = GUN_LEVEL[~hi & 7];
  const uint16_t v = ((r >> 3) << 11) | ((g >> 2) << 5) | (b >> 3);
  return (uint16_t)((v << 8) | (v >> 8));
}

void elevator::prepare_frame(void) {
  vblank.read(video);
  for (uint8_t i = 0; i < PENS; i++) {
    palette[i] = pen(video.pal[2 * i], video.pal[2 * i + 1]);
  }
  turned = (video.mode & MODE_FLIP_XY) == MODE_FLIP_XY;
  prepareSprites();
}

// visible native sprites (0x10-0x17 do not exist) in MAME draw order:
// 0x1e first (bottom) .. 0x00, 0x1f last (top)
void elevator::prepareSprites(void) {
  active_sprites = 0;
  if (!(video.mode & MODE_SPRITES)) {
    return;
  }

  for (int8_t n = SPRITES - 1; n >= 0; n--) {
    const uint8_t which = (n - 1) & (SPRITES - 1);
    if (which >= NO_SPRITE_FIRST && which <= NO_SPRITE_LAST) {
      continue;
    }

    const uint8_t *s = &video.spr[4 * which];
    const uint8_t sy = SPRITE_Y_BASE - s[1];
    if (sy >= SPRITE_Y_BASE) {
      continue;
    }

    // turned: MAME draws at 238 - x, 242 - y, flipped; turned back 180
    // degrees that is x + 2, y - 2
    sprite_S &d = sprite[active_sprites++];
    d.x = (uint8_t)(s[0] - 1 + (turned ? 2 : 0));
    d.y = (uint8_t)(sy - (turned ? 2 : 0));
    d.code = s[3] & 0x3f;
    d.flags = (s[3] & 0x40) ? 1 : 0;   // character RAM bank
    d.color = 2 * ((video.colorbank[1] >> 4) & 3) + ((s[2] >> 2) & 1);
    d.flip_x = s[2] & 1;
    d.flip_y = (s[2] >> 1) & 1;
  }
}

static inline uint32_t charRow(const uint8_t *c) {
  return spread[c[0]] | (spread[c[PLANE]] << 1) | (spread[c[2 * PLANE]] << 2);
}

// native x of tilemap column 0 (MAME copy_layer). turned: MAME's flipped
// scroll x, turned back 180 degrees, has the fine scroll and fudge negated.
static inline uint8_t layerScrollX(uint8_t w, uint8_t sx, bool turned) {
  static const int8_t FUDGE1[3] = {3, 1, -1};
  static const int8_t FUDGE2[3] = {8, 10, 12};
  const int fine = ((sx + FUDGE1[w]) & 7) + FUDGE2[w];
  return (uint8_t)(-(sx & 0xf8) + (turned ? -fine : fine));
}

// tilemap w on native lines y0..y0+7: source column c lands at native x
// 8c + scrollx, its lines move by colscroll[c] + scrolly (MAME copy_layer;
// turned: y is the same).
void GAME_IRAM elevator::drawLayer(uint8_t w, uint8_t y0) {
  const uint8_t scrollx = layerScrollX(w, video.scroll[2 * w], turned);
  const uint8_t sy = video.scroll[2 * w + 1];
  const uint8_t cb = w == 2 ? video.colorbank[1] : video.colorbank[0] >> (4 * w);
  const uint8_t *chars = charram + ((cb & 0x08) ? CHAR_BANK : 0);
  const uint16_t *pal = &palette[8 * (cb & 7)];
  const uint8_t *map = video.tilemap[w];

  for (uint8_t c = 0; c < 32; c++) {
    const uint8_t x0 = (8 * c + scrollx) & 0xff;
    const int px0 = x0 - CROP;
    const bool inside = px0 >= 0 && px0 <= WIDTH - 8;   // no wrap, no clip
    const uint8_t dy = video.colscroll[32 * w + c] + sy;

    for (uint8_t l = 0; l < 8; l++) {
      const uint8_t srcy = y0 + l + dy;
      const uint8_t code = map[(srcy >> 3) * 32 + c];
      const uint32_t row = charRow(chars + 8 * code + (srcy & 7));
      if (!row) {
        continue;
      }

      uint16_t *dst = frame_buffer + l * WIDTH;
      if (inside) {
        uint16_t *d = dst + px0;
        for (uint32_t r = row; r; r >>= 4, d++) {
          if (r & 7) {
            *d = pal[r & 7];
          }
        }
        continue;
      }

      for (uint8_t k = 0; k < 8; k++) {
        const uint8_t p = (row >> (4 * k)) & 7;
        const int px = (px0 + k) & 0xff;   // native x wraps at 256
        if (p && px < WIDTH) {
          dst[px] = pal[p];
        }
      }
    }
  }
}

// one line of a 16x16 sprite, characters 4 code + 0..3 (TL TR BL BR),
// drawn at x and x - 256, clipped to native x 3..254
void GAME_IRAM elevator::drawSpriteLine(const sprite_S &s, uint8_t y, uint16_t *dst) {
  const uint8_t r = s.flip_y ? 15 - (y - s.y) : y - s.y;
  const uint8_t *chars = charram + (s.flags ? CHAR_BANK : 0) + 8 * (4 * s.code + 2 * (r >> 3)) + (r & 7);
  const uint32_t half[2] = {charRow(chars), charRow(chars + 8)};
  if (!(half[0] | half[1])) {
    return;
  }

  const uint16_t *pal = &palette[8 * s.color];
  for (uint8_t xx = 0; xx < 16; xx++) {
    const uint8_t sxx = s.flip_x ? 15 - xx : xx;
    const uint8_t p = (half[sxx >> 3] >> (4 * (sxx & 7))) & 7;
    if (!p) {
      continue;
    }
    const int nx = (s.x + xx) & 0xff;
    if (nx < SPRITE_X_MIN || nx > SPRITE_X_MAX || nx < CROP || nx >= CROP + WIDTH) {
      continue;
    }
    dst[nx - CROP] = pal[p];
  }
}

void GAME_IRAM elevator::drawSprites(uint8_t y0) {
  for (int i = 0; i < active_sprites; i++) {
    const sprite_S &s = sprite[i];
    for (uint8_t l = 0; l < 8; l++) {
      const uint8_t y = y0 + l;
      if ((uint8_t)(y - s.y) < 16) {
        drawSpriteLine(s, y, frame_buffer + l * WIDTH);
      }
    }
  }
}

// strips 4..31 = native lines 16..239, back to front per the priority PROM.
// Flip x+y set (turned): MAME draws the picture turned 180 degrees, drawn
// here unflipped with turned offsets and turned as a whole. ROT180 screen
// (jungleh sets flip in play) turns it once more. Turned 180 degrees, panel
// strip row shows native strip FIRST_ROW + LAST_ROW - 1 - row; reversing the
// whole strip buffer turns it (the crop is symmetric, native x 8..247 or none).
// turns a strip buffer of n pixels 180 degrees
static inline void GAME_IRAM reverseStrip(uint16_t *a, int n) {
  uint16_t *b = a + n - 1;
  while (a < b) {
    const uint16_t t = *a;
    *a++ = *b;
    *b-- = t;
  }
}

void GAME_IRAM elevator::render_row(short row) {
  if (rotated()) {
    renderRot270(row);
    return;
  }
  if (row < FIRST_ROW || row >= LAST_ROW) {
    return;
  }
  if ((variant.orientation == ROT180) == turned) {
    renderStrip(row);
    return;
  }

  renderStrip(FIRST_ROW + LAST_ROW - 1 - row);
  reverseStrip(frame_buffer, 8 * WIDTH);
}

void GAME_IRAM elevator::renderStrip(short row) {
  const uint8_t y0 = VIS_TOP + 8 * (row - FIRST_ROW);
  const uint16_t bg = palette[8 * (video.colorbank[1] & 7)];
  for (int i = 0; i < 8 * WIDTH; i++) {
    frame_buffer[i] = bg;
  }

  const uint8_t *order = draw_order + 4 * (video.prio & 0x1f);
  for (uint8_t i = 0; i < 4; i++) {
    const uint8_t plane = order[i];
    if (plane == 0) {
      drawSprites(y0);
      continue;
    }
    if (video.mode & (MODE_LAYER1 << (plane - 1))) {
      drawLayer(plane - 1, y0);
    }
  }
}

// ---- ROT270 (alpine), ROT90 ----
//
// The screen is turned: native x runs up the panel, native line y across.
// Panel strip row shows native x 271 - 8 row - l on its line l (strips 2..33
// = native x 255..0), panel column = native line y - 16.
//
//   native 256 x 224              panel 224 x 256 (strips 2..33)
//   y 16 +---------> x 255        x 255 +-----------> y 239
//        |                              |
//   y 239 v                         x 0  v
//
// ROT90 screen or flip x+y set (turned, as ROT0/ROT180): the picture turned
// 180 degrees, panel strip row shows strip ROT_FIRST_ROW + ROT_LAST_ROW - 1 -
// row, reversed. ROT90 with flip (spacecr in play) is upright again.

static constexpr uint8_t ROT_FIRST_ROW = 2, ROT_LAST_ROW = 34;
static constexpr uint8_t VIS_BOTTOM = 239;

static inline uint8_t planePixel(const uint8_t *c, uint8_t bit) {
  return ((c[0] >> bit) & 1) | (((c[PLANE] >> bit) & 1) << 1) | (((c[2 * PLANE] >> bit) & 1) << 2);
}

void GAME_IRAM elevator::renderRot270(short row) {
  if (row < ROT_FIRST_ROW || row >= ROT_LAST_ROW) {
    return;
  }
  const bool upside_down = (variant.orientation == ROT90) != turned;
  if (upside_down) {
    row = ROT_FIRST_ROW + ROT_LAST_ROW - 1 - row;
  }

  const uint8_t x0 = (uint8_t)(264 - 8 * row);   // native x on line 7
  const uint16_t bg = palette[8 * (video.colorbank[1] & 7)];
  for (int i = 0; i < 8 * ROT_WIDTH; i++) {
    frame_buffer[i] = bg;
  }

  const uint8_t *order = draw_order + 4 * (video.prio & 0x1f);
  for (uint8_t i = 0; i < 4; i++) {
    const uint8_t plane = order[i];
    if (plane == 0) {
      drawSpritesRot(x0);
      continue;
    }
    if (video.mode & (MODE_LAYER1 << (plane - 1))) {
      drawLayerRot(plane - 1, x0);
    }
  }
  if (upside_down) {
    reverseStrip(frame_buffer, 8 * ROT_WIDTH);
  }
}

// tilemap w on native x0..x0+7 (MAME copy_layer, as drawLayer): native x
// shows tile column c = (x - scrollx) >> 3, at most two columns per strip;
// each column's lines move by colscroll[c] + scrolly
void GAME_IRAM elevator::drawLayerRot(uint8_t w, uint8_t x0) {
  const uint8_t scrollx = layerScrollX(w, video.scroll[2 * w], turned);
  const uint8_t sy = video.scroll[2 * w + 1];
  const uint8_t cb = w == 2 ? video.colorbank[1] : video.colorbank[0] >> (4 * w);
  const uint8_t *chars = charram + ((cb & 0x08) ? CHAR_BANK : 0);
  const uint16_t *pal = &palette[8 * (cb & 7)];
  const uint8_t *map = video.tilemap[w];

  // i = x - x0 = 0..7: tile pixel k = x0 - scrollx + i
  const uint8_t k0 = (uint8_t)(x0 - scrollx);
  uint8_t i = 0;
  while (i < 8) {
    const uint8_t c = (uint8_t)(k0 + i) >> 3;
    const uint8_t bit0 = (k0 + i) & 7;
    const uint8_t n = 8 - bit0 < 8 - i ? 8 - bit0 : 8 - i;   // pixels in this column
    const uint8_t dy = video.colscroll[32 * w + c] + sy;

    for (uint8_t y = VIS_TOP; y <= VIS_BOTTOM; y++) {
      const uint8_t srcy = y + dy;
      const uint8_t code = map[(srcy >> 3) * 32 + c];
      const uint32_t px = charRow(chars + 8 * code + (srcy & 7)) >> (4 * bit0);
      if (!px) {
        continue;
      }
      uint16_t *dst = frame_buffer + (7 - i) * ROT_WIDTH + (y - VIS_TOP);
      for (uint8_t j = 0; j < n; j++, dst -= ROT_WIDTH) {
        const uint8_t p = (px >> (4 * j)) & 7;
        if (p) {
          *dst = pal[p];
        }
      }
    }
    i += n;
  }
}

// 16x16 sprites on native x0..x0+7, drawn at x and x - 256, clipped to
// native x 3..254 and lines 16..239
void GAME_IRAM elevator::drawSpritesRot(uint8_t x0) {
  for (int s = 0; s < active_sprites; s++) {
    const sprite_S &d = sprite[s];
    const uint16_t *pal = &palette[8 * d.color];
    const uint8_t *bank = charram + (d.flags ? CHAR_BANK : 0) + 8 * 4 * d.code;

    for (uint8_t i = 0; i < 8; i++) {
      const uint8_t x = x0 + i;
      const uint8_t xx = (uint8_t)(x - d.x);
      if (xx >= 16 || x < SPRITE_X_MIN || x > SPRITE_X_MAX) {
        continue;
      }
      const uint8_t sxx = d.flip_x ? 15 - xx : xx;
      uint16_t *line = frame_buffer + (7 - i) * ROT_WIDTH;

      for (uint8_t yy = 0; yy < 16; yy++) {
        const int y = d.y + yy;
        if (y < VIS_TOP || y > VIS_BOTTOM) {
          continue;
        }
        const uint8_t r = d.flip_y ? 15 - yy : yy;
        const uint8_t *c = bank + 8 * (2 * (r >> 3) + (sxx >> 3)) + (r & 7);
        const uint8_t p = planePixel(c, sxx & 7);
        if (p) {
          line[y - VIS_TOP] = pal[p];
        }
      }
    }
  }
}

// ---- Collision registers ----
//
// d400-d402: sprite/sprite, bit (n & 7) of register n >> 3 (sprites 0x18-0x1f
// in d402) marks the higher sprite of a touching pair; d403 b0-2: a sprite
// touches tilemap 1-3. Opaque = pen not 0. Flip x+y: sprite/layer test in
// MAME's flipped picture, here turned back 180 degrees (as drawn turned).

static constexpr uint8_t COLL_SPRITE_LAYER = 3;
static constexpr uint8_t LAST_SPRITE = SPRITES - 1;   // marks the lower sprite of its pair

// opaque pixels of a sprite (4 RAM bytes) as 16 rows, bit xx = column xx
void elevator::spriteMask(const uint8_t *s, uint16_t mask[16]) {
  const uint8_t *bank = charram + ((s[3] & 0x40) ? CHAR_BANK : 0) + 8 * 4 * (s[3] & 0x3f);
  const bool flip_x = s[2] & 1, flip_y = s[2] & 2;
  for (uint8_t yy = 0; yy < 16; yy++) {
    const uint8_t r = flip_y ? 15 - yy : yy;
    const uint8_t *c = bank + 8 * 2 * (r >> 3) + (r & 7);
    uint16_t m = (uint16_t)((c[0] | c[PLANE] | c[2 * PLANE]) |
                            ((c[8] | c[8 + PLANE] | c[8 + 2 * PLANE]) << 8));
    if (flip_x) {
      uint16_t f = 0;
      for (uint8_t b = 0; b < 16; b++) {
        f |= ((m >> b) & 1) << (15 - b);
      }
      m = f;
    }
    mask[yy] = m;
  }
}

// opaque pixels of live tilemap w on native line y, x .. x + 15 (bit i =
// x + i, wraps at 256), scrolled as drawn (MAME copy_layer; flip: turned)
uint16_t elevator::layerMask(uint8_t w, uint8_t x, uint8_t y, bool flip) {
  const uint8_t scrollx = layerScrollX(w, scroll[2 * w], flip);
  const uint8_t cb = w == 2 ? colorbank[1] : colorbank[0] >> (4 * w);
  const uint8_t *chars = charram + ((cb & 0x08) ? CHAR_BANK : 0);
  const uint8_t *map = &memory[TILEMAP_OFS + w * TILEMAP_SIZE];

  uint16_t mask = 0;
  uint8_t i = 0;
  while (i < 16) {
    const uint8_t k = (uint8_t)(x + i - scrollx);
    const uint8_t c = k >> 3, bit = k & 7;
    const uint8_t srcy = y + memory[COLSCROLL_OFS + 32 * w + c] + scroll[2 * w + 1];
    const uint8_t *ch = chars + 8 * map[(srcy >> 3) * 32 + c] + (srcy & 7);
    const uint8_t opaque = (uint8_t)((ch[0] | ch[PLANE] | ch[2 * PLANE]) >> bit);
    mask |= (uint16_t)(opaque << i);
    i += 8 - bit;
  }
  return mask;
}

// MAME check_sprite_sprite_collision + check_sprite_layer_collision on the
// shown sprite page; ORs into the registers until the game clears them
void elevator::checkCollision(void) {
  if (!(video_mode & MODE_SPRITES)) {
    return;
  }

  const uint8_t *spr = &memory[SPR_OFS + ((video_mode & MODE_SPR_PAGE) ? SPR_SIZE : 0)];
  uint16_t mask[SPRITES][16];
  uint8_t sx[SPRITES], sy[SPRITES];
  bool on[SPRITES] = {};
  for (uint8_t n = 0; n < SPRITES; n++) {
    if (n >= NO_SPRITE_FIRST && n <= NO_SPRITE_LAST) {
      continue;
    }
    sx[n] = spr[4 * n] - 1;
    sy[n] = SPRITE_Y_BASE - spr[4 * n + 1];
    on[n] = sy[n] < SPRITE_Y_BASE;
    if (on[n]) {
      spriteMask(&spr[4 * n], mask[n]);
    }
  }

  // sprite/sprite: overlap of the two masks, MAME's rough test first
  for (uint8_t a = 0; a < SPRITES; a++) {
    if (!on[a]) {
      continue;
    }
    for (uint8_t b = a + 1; b < SPRITES; b++) {
      if (!on[b] || abs((int8_t)sx[a] - (int8_t)sx[b]) >= 16 || abs((int8_t)sy[a] - (int8_t)sy[b]) >= 16) {
        continue;
      }

      // the lower of each coordinate at 0, the other at the distance; MAME's
      // pixel test finds nothing 16 or more apart (pairs across the x wrap)
      const int ax = sx[a] < sx[b] ? 0 : sx[a] - sx[b], bx = sx[a] < sx[b] ? sx[b] - sx[a] : 0;
      const int ay = sy[a] < sy[b] ? 0 : sy[a] - sy[b], by = sy[a] < sy[b] ? sy[b] - sy[a] : 0;
      if (ax >= 16 || bx >= 16 || ay >= 16 || by >= 16) {
        continue;
      }
      const int miny = ay > by ? ay : by;
      bool hit = false;
      for (int y = miny; y < 16 && !hit; y++) {
        const uint32_t ma = (uint32_t)mask[a][y - ay] << ax, mb = (uint32_t)mask[b][y - by] << bx;
        hit = (ma & mb & 0xffff) != 0;
      }
      if (!hit) {
        continue;
      }

      const uint8_t marked = b == LAST_SPRITE ? a : b;
      const uint8_t reg = (marked >> 3) == 3 ? 2 : marked >> 3;
      collision[reg] |= 1 << (marked & 7);
    }
  }

  // sprite/layer: any opaque sprite pixel over an opaque tile pixel
  const bool flip = (video_mode & MODE_FLIP_XY) == MODE_FLIP_XY;
  const uint8_t dx = flip ? 2 : 0, dy = flip ? -2 : 0;
  for (uint8_t n = 0; n < SPRITES; n++) {
    if (!on[n]) {
      continue;
    }
    for (uint8_t w = 0; w < LAYERS; w++) {
      const uint8_t bit = 1 << w;
      if (!(video_mode & (MODE_LAYER1 << w)) || (collision[COLL_SPRITE_LAYER] & bit)) {
        continue;
      }
      for (uint8_t yy = 0; yy < 16; yy++) {
        if (mask[n][yy] && (mask[n][yy] & layerMask(w, sx[n] + dx, sy[n] + dy + yy, flip))) {
          collision[COLL_SPRITE_LAYER] |= bit;
          break;
        }
      }
    }
  }
}

#ifdef LED_PIN
// from logos/elevator.png: red "ACTION", green "ELEVATOR", yellow outline
static constexpr CRGB ELEVATOR_LED_A = CRGB(0xff0000);
static constexpr CRGB ELEVATOR_LED_B = CRGB(0x00ff00);
static constexpr CRGB ELEVATOR_LED_C = CRGB(0xffff00);

const CRGB elevator::MENU_LEDS[NUM_LEDS] = {
    ELEVATOR_LED_B, ELEVATOR_LED_A, ELEVATOR_LED_C, ELEVATOR_LED_C,
    ELEVATOR_LED_C, ELEVATOR_LED_A, ELEVATOR_LED_B};

// FIRE (gun shot) flashes yellow, else the menu colors
void elevator::gameLeds(CRGB *leds) {
  ledSolidIf(leds, input->buttons_get() & BUTTON_FIRE, ELEVATOR_LED_C, MENU_LEDS);
}
#endif

#endif // GAME_ELEVATOR
