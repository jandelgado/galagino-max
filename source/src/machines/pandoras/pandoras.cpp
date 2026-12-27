#include "../../catalog.h"
#ifdef GAME_PANDORAS

#include "pandoras.h"
#include "../../emulation/z80_step.h"
#include "pandoras_rom_main.h"
#include "pandoras_rom_sub.h"
#include "pandoras_rom_sound.h"
#include "pandoras_rom_i8039.h"
#include "pandoras_tiles.h"
#include "pandoras_sprites.h"
#include "pandoras_palette.h"

static constexpr int VIS_TOP = 16;      // first visible native Y
static constexpr int VIS_END = 240;     // one past last visible native Y
static constexpr int WIDTH = VIS_END - VIS_TOP;  // panel columns
static constexpr int FIRST_ROW = 2, END_ROW = 34;  // strips with picture: native X 0..255
static constexpr uint8_t SPRITE_CODES = 192;

static constexpr uint8_t TILE_BANK = 0x10, TILE_BEHIND = 0x20;  // attribute bits

// one frame = 256 lines: 6809s 3.072 MHz, Z80 1.79 MHz, i8039 7.16 MHz / 15
static constexpr int LINES = 256;
static constexpr int CYCLES_LINE = 200;
static constexpr int32_t SND_CYCLES_FRAME = 29830;
static constexpr int32_t I8039_CYCLES_FRAME = 7159090 / 15 / 60;
// lines per i8039 slice: the Z80 sends a note 3 lines after its waveform
static constexpr int I8039_LINES = 2;

static constexpr uint8_t CWAI = 2;      // m6809_state::halted

// inputs, active low
static constexpr uint8_t SYS_COIN1 = 0x01, SYS_START1 = 0x08;
static constexpr uint8_t P1_LEFT = 0x01, P1_RIGHT = 0x02, P1_UP = 0x04, P1_DOWN = 0x08;
static constexpr uint8_t P1_FIRE = 0x10;

static constexpr uint8_t AY_PORT_A = 14, AY_PORT_B = 15;
static constexpr uint8_t I8039_INT_ENABLE = 0x80, I8039_STATUS = 0x20;  // P2

pandoras::pandoras()
  : pandoras_rom_main(pandoras_rom_main_blob), pandoras_rom_sub(pandoras_rom_sub_blob),
    pandoras_rom_sound(pandoras_rom_sound_blob), pandoras_rom_i8039(pandoras_rom_i8039_blob),
    pandoras_tiles(pandoras_tiles_blob), pandoras_sprites(pandoras_sprites_blob),
    pandoras_rgb(pandoras_rgb_blob), pandoras_lut(pandoras_lut_blob) {
  // m6809_reset() reads the reset vectors through these
  main_rom = pandoras_rom_main.data();
  sub_rom = pandoras_rom_sub.data();
  sound_rom = pandoras_rom_sound.data();
  i8039_rom = pandoras_rom_i8039.data();
  tiles = pandoras_tiles.data();
  sprite_gfx = pandoras_sprites.data();
  maps = Arena::create<CpuMaps>();

  // MAME palette(): sprite pen = rgb[lut[c<<4|p]], tile pen = rgb[lut[0x100|c<<4|p]];
  // a sprite pen whose lookup is color 0 is transparent (transpen_mask)
  const uint16_t *rgb = pandoras_rgb.data();
  const uint8_t *lut = pandoras_lut.data();
  for (int c = 0; c < 16; c++) {
    sprite_opaque[c] = 0;
    for (int p = 0; p < 16; p++) {
      const uint8_t s = lut[(c << 4) | p];
      cmap_sprites[c][p] = rgb[s];
      cmap_tiles[c][p] = rgb[lut[0x100 | (c << 4) | p]];
      sprite_opaque[c] |= s ? 1u << p : 0;
    }
  }
}

void pandoras::reset() {
  machineBase::reset();   // clears memory[], resets the Z80
  Ay8910::resetBank(ay);
  main_irq_enable = sub_irq_enable = false;
  main_firq = sub_firq = false;
  main_waits = false;
  main_debt = sub_debt = 0;
  scroll_y = 0;
  sound_latch = i8039_latch = 0;
  i8039_start = false;
  snd_irq = false;
  ay_addr = i8039_status = 0;
  snd_cycles = 0;
  snd_debt = 0;

  mapCpus();
  m6809_reset_map(&main_cpu, maps->main.pages());
  m6809_reset_map(&sub_cpu, maps->sub.pages());
  sub_held = true;
  dac.reset(i8039_rom);
}

void pandoras::mapCpus(void) {
  MemMap &a = maps->main;
  a.mapRead(0x0000, 0x17ff, memory);
  a.mapWrite(0x0000, 0x17ff, memory);
  a.mapRead(0x6000, 0x67ff, memory + PANDORAS_SHARED);
  a.mapWrite(0x6000, 0x67ff, memory + PANDORAS_SHARED);
  a.mapRead(0x8000, 0xffff, main_rom);

  MemMap &b = maps->sub;
  b.mapRead(0x0000, 0x17ff, memory);
  b.mapWrite(0x0000, 0x17ff, memory);
  b.mapRead(0xc000, 0xc7ff, memory + PANDORAS_SHARED);
  b.mapRead(0xe000, 0xffff, sub_rom);
}

// sound Z80: ROM and RAM; latches, AY and the i8039 IRQ are left for
// ioRead / ioWrite
void pandoras::start() {
  reset();
  game_started = 1;
  map.mapRead(0x0000, 0x1fff, sound_rom);
  map.mapRead(0x2000, 0x23ff, memory + PANDORAS_SND_RAM);
  map.mapWrite(0x2000, 0x23ff, memory + PANDORAS_SND_RAM);
  selectCpu(0, map);
}

// ---- 6809s ----

unsigned char HAL_HOT_CODE pandoras::m6809_read_opcode(m6809_state *s, uint16_t addr) {
  return m6809_read(s, addr);
}

// I/O only: RAM and ROM are in the maps. Unmapped reads are 0 as in MAME:
// A's empty diagnostic socket 4000-5fff, B's 1e00 (polled in its sprite loop)
unsigned char HAL_HOT_CODE pandoras::m6809_read(m6809_state *s, uint16_t addr) {
  return s == &sub_cpu ? readInputs(addr) : 0;
}

uint8_t HAL_HOT_CODE pandoras::readInputs(uint16_t addr) {
  uint8_t v = 0xff;
  switch (addr) {
    case 0x1800:
      return PANDORAS_DSW1;
    case 0x1a00: {
      const unsigned int keys = input->buttons_get();
      if (keys & BUTTON_COIN) { v &= ~SYS_COIN1; }
      if (keys & BUTTON_START) { v &= ~SYS_START1; }
      return v;
    }
    case 0x1a01: {
      const unsigned int keys = input->buttons_get();
      if (keys & BUTTON_LEFT) { v &= ~P1_LEFT; }
      if (keys & BUTTON_RIGHT) { v &= ~P1_RIGHT; }
      if (keys & BUTTON_UP) { v &= ~P1_UP; }
      if (keys & BUTTON_DOWN) { v &= ~P1_DOWN; }
      if (keys & (BUTTON_FIRE | BUTTON_A)) { v &= ~P1_FIRE; }
      return v;
    }
    case 0x1a02:   // player 2
      return v;
    case 0x1a03:
      return PANDORAS_DSW3;
    case 0x1c00:
      return PANDORAS_DSW2 | (input->demoSoundsOff() ? PANDORAS_DSW2_DEMO_SOUND_OFF : 0);
  }
  return 0;
}

// LS259 at 1800-1807, on the bus of both CPUs. Ignored: Q1 unknown, Q2 / Q3
// coin counters, Q5 flip (set at boot and never cleared, see drawTiles)
void pandoras::writeLatch(uint8_t bit, bool on) {
  if (bit == 0) {
    main_irq_enable = on;
    if (!on) {
      main_cpu.irq_pending = 0;
    }
    return;
  }
  if (bit == 6) {
    sub_irq_enable = on;
    if (!on) {
      sub_cpu.irq_pending = 0;
    }
    return;
  }
  if (bit == 7) {
    if (on && sub_held) {
      m6809_reset_map(&sub_cpu, maps->sub.pages());
    }
    sub_held = !on;
  }
}

void HAL_HOT_CODE pandoras::m6809_write(m6809_state *s, uint16_t addr, uint8_t val) {
  if ((addr & 0xfff8) == 0x1800) {
    writeLatch(addr & 7, val & 1);
    return;
  }

  if (s == &sub_cpu) {
    if ((addr & 0xf800) == 0xc000) {
      memory[PANDORAS_SHARED + (addr & 0x7ff)] = val;
      main_waits = false;
      return;
    }
    if (addr == 0xa000) {
      if (!main_firq && val) {
        m6809_firq(&main_cpu);
      }
      main_firq = val;
    }
    return;   // 8000 watchdog
  }

  switch (addr) {
    case 0x1a00: scroll_y = val; return;
    case 0x1c00: snd_irq = true; return;
    case 0x1e00: sound_latch = val; return;
    case 0x2000:
      if (!sub_firq && val) {
        m6809_firq(&sub_cpu);
      }
      sub_firq = val;
      return;
  }
  // 2001 watchdog
}

// ---- Sound Z80 ----

// MAME: AY port A = i8039 status, port B = Z80 cycles / 512
unsigned char HAL_HOT_CODE pandoras::ioRead(unsigned short Addr) {
  if (Addr == 0x4000) {
    return sound_latch;
  }
  if (Addr == 0x6001) {
    switch (ay_addr) {
      case AY_PORT_A: return i8039_status;
      case AY_PORT_B: return (snd_cycles / 512) & 0x0f;
    }
    return ay[0].read(ay_addr);
  }
  return 0;
}

void HAL_HOT_CODE pandoras::ioWrite(unsigned short Addr, unsigned char Value) {
  switch (Addr) {
    case 0x6000: ay_addr = Value & 0x0f; return;
    case 0x6002: ay[0].write(ay_addr, Value); return;
    // INT, until P2 b7 = 0. The game writes the command right after it, before
    // the i8039 could read the latch: raised there
    case 0x8000: i8039_start = true; return;
    case 0xa000:
      i8039_latch = Value;
      if (i8039_start) {
        i8039_start = false;
        dac.irq(true);
      }
      return;
  }
}

// ---- i8039: P1 = DAC, P2 b7 INT clear / b5 status, any MOVX = latch ----

void HAL_HOT_CODE pandoras::wrI8048_port(struct i8048_state_S *state, unsigned char port, unsigned char val) {
  if (port == 1) {
    dac.port1(val);
    return;
  }
  if (port == 2) {
    if (!(val & I8039_INT_ENABLE)) {
      dac.irq(false);
    }
    i8039_status = (val & I8039_STATUS) ? 1 : 0;
  }
}

unsigned char pandoras::rdI8048_port(struct i8048_state_S *state, unsigned char port) {
  return 0xff;
}

unsigned char HAL_HOT_CODE pandoras::rdI8048_xdm(struct i8048_state_S *state, unsigned char addr) {
  return i8039_latch;
}

unsigned char HAL_HOT_CODE pandoras::rdI8048_rom(struct i8048_state_S *state, unsigned short addr) {
  return i8039_rom[addr & 0x0fff];
}

// ---- Frame ----

// CPU A's idle loop (MAME dasm), ~75 % of its time:
//   8155 LDX <$12 / LDD ,X / ASLA / BCC $813f / BSR $8160 / BRA $8155
//   8160 .. 8194: blinks the 1UP text by the frame counter <$24; RTS
// It waits for the task queue slot [<$12] to lose bit 15. Only its own IRQ
// handler or CPU B changes what the loop reads, so after one whole pass
// more passes do the same: A sleeps until its IRQ or a write of B to the
// shared RAM.
static const uint16_t IDLE_PC = 0x8155, IDLE_END = 0x8194;
static const uint8_t IDLE_PTR_DP = 0x12, IDLE_SLOT_EMPTY = 0x80;

bool HAL_HOT_CODE pandoras::mainIdle(void) {
  if (main_cpu.PC != IDLE_PC) {
    return false;
  }
  const uint16_t ptr = (main_cpu.DP << 8) | IDLE_PTR_DP;
  const uint16_t slot = (m6809_peek(&main_cpu, ptr) << 8) | m6809_peek(&main_cpu, ptr + 1);
  if (!(m6809_peek(&main_cpu, slot) & IDLE_SLOT_EMPTY)) {
    main_waits = false;
    return false;
  }
  const bool passed = main_waits;
  main_waits = true;
  return passed;
}

// Interrupts still pending. The core polls none in m6809_step() and vectors
// a FIRQ only in m6809_irq(), which also raises the IRQ: undone here. MAME
// HOLD_LINE: the FIRQ stays pending while masked.
void HAL_HOT_CODE pandoras::pollInterrupts(m6809_state &c) {
  if (c.firq_pending && !(c.CC & M6809_CC_F)) {
    const uint8_t irq = c.irq_pending;
    m6809_irq(&c);
    c.irq_pending = irq;
    return;
  }
  if (c.irq_pending) {
    m6809_irq(&c);
  }
}

// one line of CPU A
void HAL_HOT_CODE pandoras::runMain(void) {
  main_debt += CYCLES_LINE;
  while (main_debt > 0) {
    pollInterrupts(main_cpu);
    if (main_cpu.halted == CWAI || mainIdle()) {
      main_debt = 0;
      return;
    }
    // single steps in the idle loop: 4 steps could miss its first opcode
    const bool loop = main_cpu.PC >= IDLE_PC && main_cpu.PC <= IDLE_END;
    main_debt -= m6809_step(&main_cpu, loop ? 1 : 4);
  }
}

// one line of CPU B; between frames it sleeps in CWAI
void HAL_HOT_CODE pandoras::runSub(void) {
  if (sub_held) {
    return;
  }
  sub_debt += CYCLES_LINE;
  while (sub_debt > 0) {
    pollInterrupts(sub_cpu);
    if (sub_cpu.halted == CWAI) {
      sub_debt = 0;
      return;
    }
    sub_debt -= m6809_step(&sub_cpu, 4);
  }
}

// one line of the sound Z80
void HAL_HOT_CODE pandoras::runSound(void) {
  snd_debt += SND_CYCLES_FRAME;
  while (snd_debt > 0) {
    if (snd_irq && z80IrqReady(cpu[0])) {
      IntZ80(&cpu[0], INT_RST38);
      snd_irq = false;
    }
    const int used = z80StepCycles(cpu[0]);
    snd_cycles += used;
    snd_debt -= used * LINES;
  }
}

// vblank IRQs, then 256 lines of all CPUs: B's IRQ handler waits for a flag
// that A's sets
void HAL_HOT_CODE pandoras::run_frame(void) {
  if (main_irq_enable) {
    m6809_irq(&main_cpu);
    main_waits = false;
  }
  if (sub_irq_enable && !sub_held) {
    m6809_irq(&sub_cpu);
  }

  for (int line = 0; line < LINES; line++) {
    runMain();
    runSub();
    runSound();
    if (line % I8039_LINES == 0) {
      dac.run(I8039_CYCLES_FRAME * (line + I8039_LINES) / LINES - I8039_CYCLES_FRAME * line / LINES);
    }
  }

  publishVideo();
}

// Latch what render reads, where MAME raises vblank.
void pandoras::publishVideo(void) {
  vblank.publish([this](VideoState &v) {
    memcpy(v.vram, &memory[PANDORAS_VRAM], sizeof(v.vram));
    memcpy(v.cram, &memory[PANDORAS_CRAM], sizeof(v.cram));
    memcpy(v.sprites, &memory[PANDORAS_SPRITES], sizeof(v.sprites));
    v.scroll_y = scroll_y;
  });
}

// ---- Audio ----

void pandoras::renderAudio(int16_t *out, int n) {
  Ay8910::renderBank(ay, out, n);
  dac.render(out, n);
}

// ---- Video ----

void pandoras::prepare_frame(void) {
  vblank.read(video);
}

// The tiles of map column tx in front of or behind the sprites, opaque.
// The game runs with the screen flip on, which turns the tiles but not the
// sprites: map row ty shows at panel column 8 * ty - 16 - scroll_y, wrapping
// at 256, and a clear flip bit flips.
void GAME_IRAM pandoras::drawTiles(const blit::Strip &strip, uint8_t tx, bool front) {
  const uint8_t left = VIS_TOP + video.scroll_y;  // map Y of panel column 0
  uint8_t ty = left >> 3;
  for (int x = -(left & 7); x < WIDTH; x += 8, ty = (ty + 1) & 31) {
    const uint16_t idx = ty * 32 + tx;
    const uint8_t attr = video.cram[idx];
    if (!(attr & TILE_BEHIND) != front) {
      continue;
    }
    const blit::Cells<uint32_t> tile = {tiles[((attr & TILE_BANK) << 4) | video.vram[idx]], 8, 8};
    const uint8_t flip = ((attr & 0x40) ? 0 : FLIP_ROWS) | ((attr & 0x80) ? 0 : FLIP_PIXELS);
    blit::draw(strip, tile, x, strip.top, flip, cmap_tiles[attr & 0x0f], blit::ALL);
  }
}

// MAME screen_update: tiles behind, sprites (last on top), tiles in front.
// Strip row 2..33 = native X 8 * (row - 2) .. + 7 = map column 33 - row
void GAME_IRAM pandoras::render_row(short row) {
  if (row < FIRST_ROW || row >= END_ROW || !game_started) {   // frame_buffer arrives cleared
    return;
  }

  const blit::Strip strip = {frame_buffer, WIDTH, 8 * row};
  const uint8_t tx = END_ROW - 1 - row;
  drawTiles(strip, tx, false);
  for (int offs = 0; offs < SPRITE_BYTES; offs += 4) {
    drawSprite(strip, &video.sprites[offs]);
  }
  drawTiles(strip, tx, true);
}

// MAME draw_sprites: native box X [s[1], + 16), Y [240 - s[0], + 16), no wrap.
// Codes past the ROM wrap (gfx_element: code % elements)
void GAME_IRAM pandoras::drawSprite(const blit::Strip &strip, const uint8_t *s) {
  const int top = s[1] + 8 * FIRST_ROW;
  if (top >= strip.top + blit::LINES || top + 16 <= strip.top) {
    return;
  }

  const uint8_t attr = s[3], color = attr & 0x0f;
  const uint8_t code = s[2] < SPRITE_CODES ? s[2] : s[2] - SPRITE_CODES;
  const blit::Cells<uint32_t> cells = {sprite_gfx[code], 16, 16};
  const uint8_t flip = ((attr & 0x40) ? 0 : FLIP_ROWS) | ((attr & 0x80) ? 0 : FLIP_PIXELS);
  blit::draw(strip, cells, s[0] - VIS_TOP, top, flip, cmap_sprites[color], sprite_opaque[color]);
}

#ifdef LED_PIN
// logo colors (logos/pandoras.png): red letters, orange outline
static constexpr CRGB PANDORAS_LED_A(0xdb0000), PANDORAS_LED_B(0xc55e00);

const CRGB pandoras::MENU_LEDS[NUM_LEDS] = {
    PANDORAS_LED_B, PANDORAS_LED_A, PANDORAS_LED_A, PANDORAS_LED_A,
    PANDORAS_LED_A, PANDORAS_LED_A, PANDORAS_LED_B};

// orange while FIRE is held
void pandoras::gameLeds(CRGB *leds) {
  ledSolidIf(leds, input->buttons_get() & BUTTON_FIRE, PANDORAS_LED_B, MENU_LEDS);
}
#endif

#endif // GAME_PANDORAS
