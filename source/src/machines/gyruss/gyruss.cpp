#include "../../catalog.h"
#ifdef GAME_GYRUSS

#include "gyruss.h"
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
// instructions and 4 cycles of the 6809 (as tuned by the original port).
static const int SLICES = 1536;
static const int SLICES_PER_LINE = 6;
static const int LINES = SLICES / SLICES_PER_LINE;
static const int MAIN_STEPS = 3;
static const int SUB_CYCLES = 4;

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
}

// ============================================================
// Sub 6809 memory map
// ============================================================

unsigned char gyruss::m6809_read(m6809_state *s, uint16_t addr) {
  if (addr == SUB_SCANLINE) {
    multiplexUsed = 1;
    return scanline_counter;
  }
  if (addr >= SUB_RAM && addr < SUB_RAM + sizeof(sub_ram)) {
    return sub_ram[addr - SUB_RAM];
  }
  if (addr >= SUB_SHARED && addr < SUB_SHARED + sizeof(shared_ram)) {
    return shared_ram[addr - SUB_SHARED];
  }
  // ROM at E000-FFFF only (no mirror, as MAME)
  if (addr >= SUB_ROM) {
    return sub_raw_ptr[addr - SUB_ROM];
  }
  return OPEN_BUS;
}

void gyruss::m6809_write(m6809_state *s, uint16_t addr, uint8_t val) {
  if (addr >= SUB_RAM && addr < SUB_RAM + sizeof(sub_ram)) {
    sub_ram[addr - SUB_RAM] = val;
    return;
  }
  if (addr >= SUB_SHARED && addr < SUB_SHARED + sizeof(shared_ram)) {
    shared_ram[addr - SUB_SHARED] = val;
    return;
  }
  // SUB_IRQ_ACK (MAME gyruss_irq_clear_w): the IRQ mask is the main CPU's
  // LS259 Q1 (C181), the ack needs no state here
}

unsigned char gyruss::m6809_read_opcode(m6809_state *s, uint16_t addr) {
  // ROM opcodes come from rom_direct, Konami-1 decrypted by the core
  return m6809_read(s, addr);
}

// ============================================================
// i8039 drum MCU (MAME: p1_out_cb -> dac_w, io_map 00-ff -> soundlatch2)
// ============================================================

void gyruss::wrI8048_port(struct i8048_state_S *state, unsigned char port, unsigned char val) {
  // P2 (IRQ clear) needs nothing: the core's IRQ is a one-shot
  if (port == 1) {
    i8039_dac = val;
  }
}

unsigned char gyruss::rdI8048_port(struct i8048_state_S *state, unsigned char port) {
  if (port == 0) {
    return soundlatch2;  // INS A,BUS
  }
  return OPEN_BUS;
}

unsigned char gyruss::rdI8048_xdm(struct i8048_state_S *state, unsigned char addr) {
  return soundlatch2;  // MOVX A,@R
}

unsigned char gyruss::rdI8048_rom(struct i8048_state_S *state, unsigned short addr) {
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
  m6809_reset(&sub_cpu);

  // instruction fetches straight from ROM, decrypted by the core, skipping
  // the per-byte callback chain; must follow m6809_reset(), which clears it
  sub_cpu.rom_direct = sub_raw_ptr;
  sub_cpu.rom_base = SUB_ROM;
  sub_cpu.rom_size = SUB_ROM_SIZE;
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

unsigned char gyruss::ioRead(unsigned short Addr) {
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

void gyruss::ioWrite(unsigned short Addr, unsigned char Value) {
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

void gyruss::outZ80(unsigned short Port, unsigned char Value) {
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

unsigned char gyruss::inZ80(unsigned short Port) {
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
uint8_t gyruss::audioTimer() const {
  static const uint8_t timer[10] = {0x00, 0x01, 0x02, 0x03, 0x04, 0x09, 0x0a, 0x0b, 0x0a, 0x0d};
  return timer[(audio_cycles / 1024) % 10];
}

// ============================================================
// Frame execution
// ============================================================

// Drum samples into the ring, ahead of the consumer: the 8039 runs
// DRUM_STEPS instructions per 24 kHz sample, so the pitch holds even when
// production comes in bursts (dkong transfer buffer style).
void gyruss::produceDrumSamples(void) {
  while (((uint16_t)(drum_wr - drum_rd) & (DRUM_RING - 1)) < DRUM_FILL) {
    if (i8039_irq) {
      i8039_cpu.notINT = false;
      i8039_irq = false;
    }
    for (int k = 0; k < DRUM_STEPS; k++) {
      i8048_step(&i8039_cpu);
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
void gyruss::runAudio(int steps) {
  Z80 &z = cpu[CPU_AUDIO];
  const bool timer_set = audioTimer() & TIMER_EDGE_BIT;
  const uint16_t wait_pc = timer_set ? AUDIO_WAIT_SET_PC : AUDIO_WAIT_CLEAR_PC;
  for (int i = 0; i < steps; i++) {
    if (sound_irq && (z.IFF & IFF_1)) {
      IntZ80(&z, INT_RST38);
      sound_irq = false;
    }
    if (z.PC.W == wait_pc) {
      ay_address[TIMER_CHIP] = TIMER_PORT;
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

bool gyruss::mainIdle() {
  if (cpu[CPU_MAIN].PC.W != MAIN_IDLE_PC) {
    return false;
  }
  const uint16_t slot = (rdZ80(QUEUE_PTR_HI) << 8) | rdZ80(QUEUE_PTR_LO);
  return rdZ80(slot) & QUEUE_SLOT_EMPTY;
}

void gyruss::run_frame(void) {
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
    m6809_step(&sub_cpu, SUB_CYCLES);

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

static const int SCREEN_W = 224;
static const int TILE_CODES = 512;
static const int TILE_BANK = 256;

void gyruss::blit_tile(short row, char col) {
  // column-major video RAM, CRT rotated by 90 degrees
  const int vram_row = row - 2;
  const int vram_col = 29 - col;
  if (vram_row < 0 || vram_row >= 32 || vram_col < 0 || vram_col >= 32) {
    return;
  }

  const uint16_t vram_addr = (31 - vram_col) * 32 + vram_row;
  const uint8_t color_attr = memory[CRAM + vram_addr];
  uint16_t tile_code = ((color_attr & 0x20) ? TILE_BANK : 0) + memory[VRAM + vram_addr];
  if (tile_code >= TILE_CODES) {
    tile_code = 0;
  }

  const uint8_t flip_x = (color_attr >> 6) & 1;
  const uint8_t flip_y = (color_attr >> 7) & 1;
  const unsigned short *tile_data = gyruss_tilemap[tile_code];
  const unsigned short *colors = gyruss_char_colormap[color_attr & 0x0F];
  unsigned short *ptr = frame_buffer + 8 * col;

  for (int r = 0; r < 8; r++) {
    const unsigned short pix = tile_data[flip_y ? 7 - r : r];
    if (flip_x) {
      for (int c = 0; c < 8; c++) {
        ptr[c] = colors[(pix >> ((7 - c) * 2)) & 3];
      }
    } else {
      for (int c = 0; c < 8; c++) {
        ptr[c] = colors[(pix >> (c * 2)) & 3];
      }
    }
    ptr += SCREEN_W;
  }
}

void gyruss::blit_sprite(short row, unsigned char s_idx) {
  const struct sprite_S *s = &sprite[s_idx];

  // 16 wide (frame_x) x 8 high (frame_y) after ROT90
  const int spr_start_y = s->y;
  const int row_pixel_start = row * 8;
  if (spr_start_y >= row_pixel_start + 8 || spr_start_y + 8 <= row_pixel_start) {
    return;
  }

  int code = s->code + (s->color_block ? TILE_BANK : 0);
  if (code >= TILE_CODES) {
    code = 0;
  }
  const unsigned short *colors = gyruss_sprite_colormap[(unsigned char)s->color];

  // visible frame_y range within this strip
  const int c_start = row_pixel_start > spr_start_y ? row_pixel_start - spr_start_y : 0;
  const int c_end = row_pixel_start + 8 < spr_start_y + 8 ? row_pixel_start + 8 - spr_start_y : 8;
  const int y_base = spr_start_y - row_pixel_start;

  // Sprites are stored unflipped (4x less memory) and flipped here
  for (int r = 0; r < 16; r++) {
    const int screen_x = s->x + r;
    if (screen_x < 0 || screen_x >= SCREEN_W) {
      continue;
    }

    const uint32_t row_data = gyruss_sprites[code][s->flip_y ? 15 - r : r];
    for (int c = c_start; c < c_end; c++) {
      const uint8_t px = (row_data >> ((s->flip_x ? 7 - c : c) * 4)) & 0x0F;
      if (px) {
        frame_buffer[(y_base + c) * SCREEN_W + screen_x] = colors[px];
      }
    }
  }
}

void gyruss::render_row(short row) {
  static const short FIRST_ROW = 2, END_ROW = 34, COLS = 28;
  if (row < FIRST_ROW || row >= END_ROW) {
    return;
  }

  for (char col = 0; col < COLS; col++) {
    blit_tile(row, col);
  }
  for (int s = 0; s < active_sprites; s++) {
    blit_sprite(row, s);
  }
}

// ============================================================
// Logo, LEDs
// ============================================================

const Logo &gyruss::logo(void) {
  return gyruss_logo;
}

#ifdef LED_PIN
void gyruss::menuLeds(CRGB *leds) {
  static const CRGB menu_leds[7] = {LED_BLUE, LED_CYAN, LED_WHITE, LED_CYAN, LED_WHITE, LED_CYAN, LED_BLUE};
  memcpy(leds, menu_leds, NUM_LEDS * sizeof(CRGB));
}

void gyruss::gameLeds(CRGB *leds) {
  menuLeds(leds);
}
#endif

#endif // GAME_GYRUSS
