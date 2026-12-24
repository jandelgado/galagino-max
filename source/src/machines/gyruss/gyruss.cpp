#include "../../catalog.h"
#ifdef GAME_GYRUSS

#include "gyruss.h"
#include "../../emulation/blit.h"
#include "../../emulation/z80_step.h"
#include "gyruss_rom_main.h"
#include "gyruss_rom_sub.h"
#include "gyruss_rom_audio.h"
#include "gyruss_rom_i8039.h"
#include "gyruss_tilemap.h"
#include "gyruss_spritemap.h"

// main Z80 address map
static const uint16_t MAIN_ROM_END = 0x6000;
static const uint16_t MAIN_CRAM = 0x8000;
static const uint16_t MAIN_VRAM = 0x8400;
static const uint16_t MAIN_WRAM = 0x9000;
static const uint16_t MAIN_WRAM_END = 0xA000;
static const uint16_t MAIN_SHARED = 0xA000;
static const uint16_t MAIN_SHARED_END = 0xA800;
static const uint16_t VIDEO_RAM_MASK = 0x3FF;
static const uint16_t IN_DSW2 = 0xC000;
static const uint16_t IN_SYSTEM = 0xC080;   // read: coin, start
static const uint16_t IN_P1 = 0xC0A0;
static const uint16_t IN_P2 = 0xC0C0;
static const uint16_t IN_DSW1 = 0xC0E0;
static const uint16_t IN_DSW3 = 0xC100;
static const uint16_t OUT_SOUND_IRQ = 0xC080;  // write: audio Z80 IRQ
static const uint16_t OUT_SOUND_CMD = 0xC100;
static const uint16_t OUT_LATCH = 0xC180;      // LS259 C180-C187
static const uint8_t OPEN_BUS = 0xFF;

// audio Z80 address map
static const uint16_t AUDIO_ROM_END = 0x4000;
static const uint16_t AUDIO_RAM_START = 0x6000;
static const uint16_t AUDIO_RAM_END = 0x6400;
static const uint16_t AUDIO_LATCH = 0x8000;

// sub 6809 address map
static const uint16_t SUB_SCANLINE = 0x0000;
static const uint16_t SUB_IRQ_ACK = 0x2000;
static const uint16_t SUB_RAM = 0x4000;
static const uint16_t SUB_SHARED = 0x6000;
static const uint16_t SUB_ROM = 0xE000;
static const uint16_t SUB_ROM_SIZE = 0x2000;

// One frame: 256 scanlines of 6 slices; a slice runs 3 main Z80
// instructions and 4 of the 6809 (as tuned by the original port).
static const int SLICES = 1536;
static const int SLICES_PER_LINE = 6;
static const int LINES = SLICES / SLICES_PER_LINE;
static const int MAIN_STEPS = 3;
static const int SUB_STEPS = 4;

// audio Z80 at 14.318181 MHz / 4: 59659 cycles a frame, about 8 per
// instruction (estimate, StepZ80 counts no cycles)
static const int AUDIO_CYCLES_PER_STEP = 8;
static const int32_t AUDIO_STEPS_PER_FRAME = 59659 / AUDIO_CYCLES_PER_STEP;

gyruss::gyruss()
  : gyruss_rom_audio(gyruss_rom_audio_blob),
    gyruss_rom_i8039(gyruss_rom_i8039_blob),
    gyruss_rom_main(gyruss_rom_main_blob),
    gyruss_rom_sub_raw(gyruss_rom_sub_raw_blob),
    gyruss_sprites(gyruss_sprites_blob),
    gyruss_tilemap(gyruss_tilemap_blob) {
  main_rom_ptr = gyruss_rom_main.data();
  audio_rom_ptr = gyruss_rom_audio.data();
  sub_raw_ptr = gyruss_rom_sub_raw.data();
  tile_cells = gyruss_tilemap.data();
  sprite_cells = gyruss_sprites.data();
  sub_map = Arena::create<MemMap>();
}

// ============================================================
// Sub 6809 memory map
// ============================================================

// RAM and ROM (E000-FFFF only, no mirror, as MAME); the core decrypts the
// ROM opcodes. Opcodes from RAM go to m6809_read_opcode undecrypted, as
// before the map.
void gyruss::mapSub() {
  sub_map->mapRead(SUB_RAM, SUB_RAM + sizeof(sub_ram) - 1, sub_ram);
  sub_map->mapWrite(SUB_RAM, SUB_RAM + sizeof(sub_ram) - 1, sub_ram);
  sub_map->mapRead(SUB_SHARED, SUB_SHARED + sizeof(shared_ram) - 1, shared_ram);
  sub_map->mapWrite(SUB_SHARED, SUB_SHARED + sizeof(shared_ram) - 1, shared_ram);
  sub_map->unmapFetch(SUB_RAM, SUB_SHARED + sizeof(shared_ram) - 1);
  sub_map->mapRead(SUB_ROM, SUB_ROM + SUB_ROM_SIZE - 1, sub_raw_ptr);
}

// I/O only: RAM and ROM are in the map
unsigned char HAL_HOT_CODE gyruss::m6809_read(m6809_state *s, uint16_t addr) {
  if (addr == SUB_SCANLINE) {
    multiplexUsed = 1;
    return scanline_counter;
  }
  return OPEN_BUS;
}

void HAL_HOT_CODE gyruss::m6809_write(m6809_state *s, uint16_t addr, uint8_t val) {
  // SUB_IRQ_ACK (MAME gyruss_irq_clear_w): the IRQ mask is the main CPU's
  // LS259 Q1 (C181), the ack needs no state here
}

unsigned char HAL_HOT_CODE gyruss::m6809_read_opcode(m6809_state *s, uint16_t addr) {
  // ROM opcodes come from the map, Konami-1 decrypted by the core
  return m6809_read(s, addr);
}

// ============================================================
// i8039 drum MCU (MAME: p1_out_cb -> dac_w, io_map 00-ff -> soundlatch2)
// ============================================================

void HAL_HOT_CODE gyruss::wrI8048_port(struct i8048_state_S *state, unsigned char port, unsigned char val) {
  // P2 (IRQ clear) needs nothing: the core's IRQ is a one-shot
  if (port == 1) {
    i8039_dac = val;
  }
}

unsigned char HAL_HOT_CODE gyruss::rdI8048_port(struct i8048_state_S *state, unsigned char port) {
  if (port == 0) {
    return soundlatch2;  // INS A,BUS
  }
  return OPEN_BUS;
}

unsigned char HAL_HOT_CODE gyruss::rdI8048_xdm(struct i8048_state_S *state, unsigned char addr) {
  return soundlatch2;  // MOVX A,@R
}

unsigned char HAL_HOT_CODE gyruss::rdI8048_rom(struct i8048_state_S *state, unsigned short addr) {
  return gyruss_rom_i8039[addr & (I8039_ROM_SIZE - 1)];
}

// ============================================================
// Init and reset
// ============================================================

// Main Z80: ROM and RAM through the map; video RAM writes stay with
// ioWrite until the boot marker (first non-zero write) starts the game.
// Audio Z80: ROM and RAM. I/O stays with ioRead / ioWrite.
void gyruss::mapMain() {
  Z80Map &m = maps[CPU_MAIN];
  m.mapRead(0x0000, MAIN_ROM_END - 1, main_rom_ptr);
  m.mapRead(MAIN_CRAM, MAIN_CRAM + VIDEO_RAM_MASK, memory + CRAM);
  m.mapWrite(MAIN_CRAM, MAIN_CRAM + VIDEO_RAM_MASK, memory + CRAM);
  m.unmap(MAIN_VRAM, MAIN_VRAM + VIDEO_RAM_MASK);
  m.mapRead(MAIN_VRAM, MAIN_VRAM + VIDEO_RAM_MASK, memory + VRAM);
  if (game_started) {
    m.mapWrite(MAIN_VRAM, MAIN_VRAM + VIDEO_RAM_MASK, memory + VRAM);
  }
  m.mapRead(MAIN_WRAM, MAIN_WRAM_END - 1, memory + WRAM);
  m.mapWrite(MAIN_WRAM, MAIN_WRAM_END - 1, memory + WRAM);
  m.mapRead(MAIN_SHARED, MAIN_SHARED_END - 1, shared_ram);
  m.mapWrite(MAIN_SHARED, MAIN_SHARED_END - 1, shared_ram);
}

void gyruss::start() {
  mapMain();

  Z80Map &a = maps[CPU_AUDIO];
  a.mapRead(0x0000, AUDIO_ROM_END - 1, audio_rom_ptr);
  a.mapRead(AUDIO_RAM_START, AUDIO_RAM_END - 1, memory + AUDIO_RAM);
  a.mapWrite(AUDIO_RAM_START, AUDIO_RAM_END - 1, memory + AUDIO_RAM);

  selectCpu(CPU_MAIN, maps[CPU_MAIN]);
}

void gyruss::reset() {
  mapSub();
  m6809_reset_map(&sub_cpu, sub_map->pages());
  sub_cpu.konami1 = 1;

  machineBase::reset();
  memset(sub_ram, 0, sizeof(sub_ram));
  memset(multiplex, 0, sizeof(multiplex));
  memset(shared_ram, 0, sizeof(shared_ram));
  sound_latch = 0;
  sound_irq = false;
  audio_cycles = 0;
  audio_steps = 0;

  // i8039: ROM copied to internal RAM and fetched directly (no callback,
  // no flash reads in the producer loop)
  i8048_reset(&i8039_cpu);
  i8039_cpu.irq_oneshot = 1;  // HOLD_LINE: cleared on acknowledge
  memcpy(&memory[I8039_ROM], gyruss_rom_i8039.data(), I8039_ROM_SIZE);
  i8039_cpu.rom_direct = &memory[I8039_ROM];
  i8039_cpu.rom_mask = I8039_ROM_SIZE - 1;
  soundlatch2 = 0;
  i8039_dac = DAC_CENTER;  // DAC idle = silence
  i8039_irq = false;
  drum_wr = drum_rd = 0;
  drum_last = DAC_CENTER;
}

// ============================================================
// Z80 I/O (pages the maps leave out)
// ============================================================

unsigned char HAL_HOT_CODE gyruss::ioRead(unsigned short Addr) {
  if (current_cpu == CPU_AUDIO) {
    return Addr == AUDIO_LATCH ? sound_latch : OPEN_BUS;
  }

  unsigned int keys;
  uint8_t v = OPEN_BUS;
  switch (Addr) {
    case IN_DSW2:
      return GYRUSS_DSW2 | (input->demoSoundsOff() ? 0x80 : 0x00);
    case IN_SYSTEM:
      keys = input->buttons_get();
      v &= keys & BUTTON_COIN ? ~0x01 : 0xFF;
      v &= keys & BUTTON_START ? ~0x08 : 0xFF;
      return v;
    case IN_P1:
      keys = input->buttons_get();
      v &= keys & BUTTON_LEFT ? ~0x01 : 0xFF;
      v &= keys & BUTTON_RIGHT ? ~0x02 : 0xFF;
      v &= keys & BUTTON_UP ? ~0x04 : 0xFF;
      v &= keys & BUTTON_DOWN ? ~0x08 : 0xFF;
      v &= keys & BUTTON_FIRE ? ~0x10 : 0xFF;
      return v;
    case IN_P2:
      return OPEN_BUS;
    case IN_DSW1:
      return GYRUSS_DSW1;
    case IN_DSW3:
      return GYRUSS_DSW3 | (input->demoSoundsOff() ? 0x01 : 0x00);
  }
  return OPEN_BUS;
}

void HAL_HOT_CODE gyruss::ioWrite(unsigned short Addr, unsigned char Value) {
  if (current_cpu == CPU_AUDIO) {
    return;  // ROM
  }

  // boot marker: the first non-zero video RAM write starts the game
  if (Addr >= MAIN_VRAM && Addr <= MAIN_VRAM + VIDEO_RAM_MASK) {
    memory[VRAM + (Addr & VIDEO_RAM_MASK)] = Value;
    if (!game_started && Value != 0) {
      game_started = 1;
      maps[CPU_MAIN].mapWrite(MAIN_VRAM, MAIN_VRAM + VIDEO_RAM_MASK, memory + VRAM);
    }
    return;
  }

  switch (Addr) {
    case OUT_SOUND_IRQ:  // MAME sh_irqtrigger_w (HOLD_LINE)
      sound_irq = true;
      return;
    case OUT_SOUND_CMD:
      sound_latch = Value;
      return;
  }

  // MAME LS259 mainlatch, one Q bit per address: Q0 NMI mask, Q5 flip
  // screen; Q1 (sub CPU IRQ mask) stays enabled, the game's init clears it
  if (Addr >= OUT_LATCH && Addr <= OUT_LATCH + 7) {
    const uint8_t bit = Value & 1;
    switch (Addr & 7) {
      case 0:
        irq_enable[0] = bit;
        break;
      case 5:
        flip_screen = bit;
        break;
    }
  }
}

// MAME audio I/O: 5 AY at stride 4 (address, read, write); 14 pulses the
// 8039's IRQ, 18 is its command latch (soundlatch2)
static const uint8_t PORT_DRUM_IRQ = 0x14;
static const uint8_t PORT_DRUM_CMD = 0x18;
static const uint8_t PORT_AY_LAST = 0x12;
static const uint8_t AY_FUNC_ADDRESS = 0;
static const uint8_t AY_FUNC_READ = 1;
static const uint8_t AY_FUNC_WRITE = 2;
static const uint8_t AY_REGS = 16;
static const uint8_t TIMER_CHIP = 2;   // AY3
static const uint8_t TIMER_PORT = 14;  // its port A register

void HAL_HOT_CODE gyruss::outZ80(unsigned short Port, unsigned char Value) {
  const uint8_t port = Port & 0xFF;
  if (port == PORT_DRUM_CMD) {
    soundlatch2 = Value;
    return;
  }
  if (port == PORT_DRUM_IRQ) {
    i8039_irq = true;
    return;
  }
  if (port > PORT_AY_LAST) {
    return;
  }

  const uint8_t chip = port / 4;
  const uint8_t func = port % 4;
  if (func == AY_FUNC_ADDRESS) {
    ay_address[chip] = Value & 0x0F;
  } else if (func == AY_FUNC_WRITE) {
    soundregs[chip * AY_REGS + ay_address[chip]] = Value;
  }
}

unsigned char HAL_HOT_CODE gyruss::inZ80(unsigned short Port) {
  const uint8_t port = Port & 0xFF;
  if (port > PORT_AY_LAST || port % 4 != AY_FUNC_READ) {
    return OPEN_BUS;
  }

  const uint8_t chip = port / 4;
  const uint8_t reg = ay_address[chip];
  if (chip == TIMER_CHIP && reg == TIMER_PORT) {
    return audioTimer();
  }
  return soundregs[chip * AY_REGS + reg];
}

// AY3 port A: a timer off the audio CPU clock (MAME gyruss_portA_r)
uint8_t HAL_HOT_CODE gyruss::audioTimer() const {
  static const uint8_t timer[10] = {0x00, 0x01, 0x02, 0x03, 0x04, 0x09, 0x0a, 0x0b, 0x0a, 0x0d};
  return timer[(audio_cycles / 1024) % 10];
}

// ============================================================
// Frame execution
// ============================================================

// i8039 main loop, left by an interrupt only:
//   0019 NOP / 001a JMP 0019
// One sample's steps are whole passes (3 cycles each), so the CPU state
// stays and only the timer advances. False: the loop has to be stepped
// (not in it, IRQ due, or the timer overflows).
static const uint16_t DRUM_IDLE_FIRST = 0x0019, DRUM_IDLE_LAST = 0x001A;
static const int DRUM_IDLE_PASS_STEPS = 2, DRUM_IDLE_PASS_CYCLES = 3;
static const int DRUM_TIMER_PRESCALE = 32;

bool HAL_HOT_CODE gyruss::drumIdle() {
  static_assert(DRUM_STEPS % DRUM_IDLE_PASS_STEPS == 0, "a sample must run whole idle passes");
  static const int CYCLES = DRUM_STEPS / DRUM_IDLE_PASS_STEPS * DRUM_IDLE_PASS_CYCLES;
  static_assert(CYCLES < DRUM_TIMER_PRESCALE, "at most one timer count per sample");
  i8048_state_S &c = i8039_cpu;
  if (c.PC < DRUM_IDLE_FIRST || c.PC > DRUM_IDLE_LAST || !c.notINT) {
    return false;
  }
  if (c.timerRunning) {
    // the core counts when cyclesUntilCount reaches a multiple of 32
    const int left = (c.cyclesUntilCount - 1) & (DRUM_TIMER_PRESCALE - 1);
    if (left < CYCLES) {
      if (c.T == 0xFF) {
        return false;
      }
      c.T++;
    }
    c.cyclesUntilCount -= CYCLES;
  }
  c.cycles += CYCLES;
  return true;
}

// Drum samples into the ring, ahead of the consumer: the 8039 runs
// DRUM_STEPS instructions per 24 kHz sample, so the pitch holds even when
// production comes in bursts (dkong transfer buffer style). The audio drains
// the ring meanwhile: the count is fixed first, else a long frame also makes
// the samples of the next one.
void HAL_HOT_CODE gyruss::produceDrumSamples(void) {
  const uint16_t level = (uint16_t)(drum_wr - drum_rd) & (DRUM_RING - 1);
  const uint16_t missing = level < DRUM_FILL ? DRUM_FILL - level : 0;
  const uint16_t count = missing < DRUM_BURST ? missing : DRUM_BURST;
  for (uint16_t n = 0; n < count; n++) {
    if (i8039_irq) {
      i8039_cpu.notINT = false;
      i8039_irq = false;
    }
    if (!drumIdle()) {
      for (int k = 0; k < DRUM_STEPS; k++) {
        i8048_step(&i8039_cpu);
      }
    }
    drum_ring[drum_wr] = i8039_dac;
    drum_wr = (drum_wr + 1) & (DRUM_RING - 1);
  }
}

// Audio CPU main loop, waits for an edge of the AY3 port A timer (bit 2),
// ~80 % of its instructions:
//   00fe LD A,0E / RST 10 / AND 04 / JR NZ,00fe   ; while the bit is set
//   0105 LD A,0E / RST 10 / AND 04 / JR Z,0105    ; while it is clear
//   0010 OUT (08),A / IN A,(09) / RET             ; RST 10: read AY3 reg A
// The timer only advances at the end of runAudio(), so a pass that starts
// at a loop head while the bit still holds repeats until the end of the
// slice: the rest is skipped. A pass leaves the AY3 address at port A
// (set here too); A and the flags are stale until the next pass reloads
// them.
static const uint16_t AUDIO_WAIT_SET_PC = 0x00FE;
static const uint16_t AUDIO_WAIT_CLEAR_PC = 0x0105;
static const uint8_t TIMER_EDGE_BIT = 0x04;

// audio Z80 for `steps` instructions; the main CPU's IRQ is held until
// the CPU takes it
void HAL_HOT_CODE gyruss::runAudio(int steps) {
  Z80 &z = cpu[CPU_AUDIO];
  const bool timer_set = audioTimer() & TIMER_EDGE_BIT;
  const uint16_t wait_pc = timer_set ? AUDIO_WAIT_SET_PC : AUDIO_WAIT_CLEAR_PC;
  for (int i = 0; i < steps; i++) {
    if (sound_irq && z80IrqReady(z)) {
      IntZ80(&z, INT_RST38);
      sound_irq = false;
    }
    if (z.PC.W == wait_pc) {
      ay_address[TIMER_CHIP] = TIMER_PORT;
      z80EndShadow(z);
      break;
    }
    StepZ80(&z);
  }
  audio_cycles += steps * AUDIO_CYCLES_PER_STEP;
}

// Main CPU idle loop (MAME dasm):
//   05f4 JP 05f7 / LD A,($5865) / LD H,A / LD A,($9433) / LD L,A /
//        LD A,(HL) / RLCA / JP C,05f4
// waits for the task queue slot (HL) to lose bit 7, ~40% of the main CPU's
// instructions. A pass restarts at 05f4 and reloads A, H and L, so slices
// are skipped there while bit 7 is still set. Checked per slice: a write
// from anywhere ends the wait within 3 instructions.
static const uint16_t MAIN_IDLE_PC = 0x05F4;
static const uint16_t QUEUE_PTR_HI = 0x5865, QUEUE_PTR_LO = 0x9433;
static const uint8_t QUEUE_SLOT_EMPTY = 0x80;

bool HAL_HOT_CODE gyruss::mainIdle() {
  if (cpu[CPU_MAIN].PC.W != MAIN_IDLE_PC) {
    return false;
  }
  const uint16_t slot = (rdZ80(QUEUE_PTR_HI) << 8) | rdZ80(QUEUE_PTR_LO);
  return rdZ80(slot) & QUEUE_SLOT_EMPTY;
}

// Sub CPU main loop, left by the vblank IRQ only: f0b6 BRA f0b6, 40-65 %
// of its instructions
static const uint16_t SUB_IDLE_PC = 0xF0B6;

void HAL_HOT_CODE gyruss::run_frame(void) {
  multiplexUsed = 0;
  multiplexUsedPart1 = 0;

  for (int i = 0; i < SLICES; i++) {
    if (i % SLICES_PER_LINE == 0) {
      scanline_counter++;

      // the audio CPU's share of this scanline
      audio_steps += AUDIO_STEPS_PER_FRAME;
      const int steps = audio_steps / LINES;
      audio_steps -= steps * LINES;
      selectCpu(CPU_AUDIO, maps[CPU_AUDIO]);
      runAudio(steps);
      selectCpu(CPU_MAIN, maps[CPU_MAIN]);
    }

    if (!mainIdle()) {
      for (int k = 0; k < MAIN_STEPS; k++) {
        StepZ80(&cpu[CPU_MAIN]);
      }
    }
    if (sub_cpu.PC != SUB_IDLE_PC) {
      m6809_step(&sub_cpu, SUB_STEPS);
    }

    if (multiplexUsed && !multiplexUsedPart1) {
      multiplexUsedPart1 = 1;
      memcpy(multiplex, &sub_ram[SPRITE_OFFS], SPRITE_BYTES);
    }
  }

  vblank.publish([this](VideoState &v) {
    v.multiplexed = multiplexUsedPart1;
    if (multiplexUsedPart1) {
      memcpy(v.first, multiplex, SPRITE_BYTES);
    }
    memcpy(v.second, &sub_ram[SPRITE_OFFS], SPRITE_BYTES);
  });

  m6809_irq(&sub_cpu);

  if (irq_enable[0]) {
    IntZ80(&cpu[CPU_MAIN], INT_NMI);
  }

#if GYRUSS_ENABLE_DRUMS
  produceDrumSamples();
#endif
}

// ============================================================
// Sprite preparation
// ============================================================

void gyruss::prepare_frame(void) {
  active_sprites = 0;
  vblank.read(video);

  // both multiplexed sets of one frame; no first set without multiplexing
  prepareSprites(video.second);
  if (video.multiplexed) {
    prepareSprites(video.first);
  }
}

void gyruss::prepareSprites(const unsigned char *sr) {
  static const short BITMAP_Y0 = 241;
  static const short FRAME_OFFSET = 16;
  for (int offs = SPRITE_BYTES - 4; offs >= 0; offs -= 4) {
    // MAME draws at bitmap (sr[offs], 241 - sr[offs + 3]), 8 wide, 16 high.
    // ROT90: frame_x = bitmap_y - 16, frame_y = bitmap_x + 16; ROM row r
    // goes to frame_x (16 wide), ROM column c to frame_y (8 high).
    const short bx = sr[offs];
    const short by = BITMAP_Y0 - sr[offs + 3];
    struct sprite_S &s = sprite[active_sprites];
    s.x = by - FRAME_OFFSET;
    s.y = bx + FRAME_OFFSET;
    s.code = ((sr[offs + 2] & 0x20) << 2) | (sr[offs + 1] >> 1);
    s.color = sr[offs + 2] & 0x0f;
    // ROT90 swaps the flip axes: MAME flip y (bit 7) reverses rows, flip x
    // (~bit 6) reverses pixels
    s.flip_y = (sr[offs + 2] >> 7) & 1;
    s.flip_x = (~sr[offs + 2] >> 6) & 1;
    s.color_block = sr[offs + 1] & 1;  // gfx bank
    active_sprites++;
  }
}

// ============================================================
// Rendering
// ============================================================

static const int16_t GYRUSS_STRIP_W = 224;
static const int TILE_BANK = 256;

// 28 columns of column-major video RAM (CRT rotated by 90 degrees), then
// the sprites, 16 x 8 on the panel
void gyruss::render_row(short row) {
  static const short FIRST_ROW = 2, END_ROW = 34, COLS = 28;
  if (row < FIRST_ROW || row >= END_ROW) {
    return;
  }

  const blit::Strip strip(frame_buffer, GYRUSS_STRIP_W, 8 * row);
  // MAME: tiles with color RAM bit 0x10 (tilemap group 0) are drawn again
  // after the sprites, all pens opaque. Remember them for that pass.
  uint8_t prio_col[COLS], prio_attr[COLS], prio_chr[COLS];
  int prio = 0;
  const auto drawTile = [&](int col, uint8_t color_attr, uint8_t chr) {
    const int code = ((color_attr & 0x20) ? TILE_BANK : 0) + chr;
    // attr bit 7 reverses the rows, bit 6 the pixels
    const uint8_t flip = (color_attr >> 7) | ((color_attr >> 5) & FLIP_PIXELS);
    const blit::Cells<uint16_t> tile = {tile_cells[code], 8, 8};
    blit::draw(strip, tile, 8 * col, 8 * row, flip, gyruss_char_colormap[color_attr & 0x0f], blit::ALL);
  };
  for (int col = 0; col < COLS; col++) {
    const uint16_t vram_addr = (col + 2) * 32 + row - FIRST_ROW;
    const uint8_t color_attr = memory[CRAM + vram_addr];
    const uint8_t chr = memory[VRAM + vram_addr];
    drawTile(col, color_attr, chr);
    if (color_attr & 0x10) {
      prio_col[prio] = col;
      prio_attr[prio] = color_attr;
      prio_chr[prio] = chr;
      prio++;
    }
  }

  for (int s = 0; s < active_sprites; s++) {
    const struct sprite_S &spr = sprite[s];
    const blit::Cells<uint32_t> cells = {sprite_cells[spr.code + (spr.color_block ? TILE_BANK : 0)], 16, 8};
    // ROT90: MAME flip x reverses the panel rows, flip y the pixels
    const uint8_t flip = spr.flip_x | (spr.flip_y << 1);
    blit::draw(strip, cells, spr.x, spr.y, flip, gyruss_sprite_colormap[(unsigned char)spr.color], blit::SKIP_PEN0);
  }

  if (active_sprites) {
    for (int p = 0; p < prio; p++) {
      drawTile(prio_col[p], prio_attr[p], prio_chr[p]);
    }
  }
}

// ============================================================
// Logo, LEDs
// ============================================================

const Logo &gyruss::logo(void) {
  return gyruss_logo;
}

#ifdef LED_PIN
const CRGB gyruss::MENU_LEDS[NUM_LEDS] = {LED_BLUE, LED_CYAN, LED_WHITE, LED_CYAN, LED_WHITE, LED_CYAN, LED_BLUE};

void gyruss::gameLeds(CRGB *leds) {
  ledShow(leds, MENU_LEDS);
}
#endif

#endif // GAME_GYRUSS
