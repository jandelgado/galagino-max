#include "../../catalog.h"
#if defined(GAME_ASTEROIDS) || defined(GAME_ASTDELUX)

#include "asteroids_board.h"

// memory map shared by the games, 15 bit address bus; VRAM 0x4000-0x47ff in
// dvgMachine
enum : uint16_t {
  RAM_END = 0x0400,
  PLAYER_RAM = 0x0200, // 0x0200-0x03ff, pages swapped by RAMSEL
  IN0 = 0x2000,        // 0x2000-0x2007, one input bit per address
  IN1 = 0x2400,        // 0x2400-0x2407
  DSW = 0x2800,        // 0x2800-0x2803, two DIP bits per address
  DVG_GO = 0x3000,
  EXPLODE = 0x3600,
  AUDIO_LATCH = 0x3c00, // 0x3c00-0x3c07, data bit 7
  NOISE_RESET = 0x3e00,
};

// IN0/IN1 bits, active high; the read returns 0x80 when set, else 0x7f
enum : uint8_t {
  IN0_CLOCK_3K = 1,
  IN0_DVG_BUSY = 2, // never set: the DVG list is decoded instantly
  IN0_ACTION = 3,   // hyperspace, shields
  IN0_FIRE = 4,
  IN1_COIN = 0,
  IN1_START1 = 3,
  IN1_THRUST = 5,
  IN1_RIGHT = 6,
  IN1_LEFT = 7,
};

static const uint8_t LATCH_DATA = 0x80;

// DVG screen 1024 x 789 (y range of MAME's visible area), upright and
// scaled by 15/64 onto 240 columns x 185 rows, centered in the 288 rows of
// the panel
static const vec2d::Rect VISIBLE = {0, 118, 1023, 906};
static const int SCALE_MUL = 15, SCALE_SHIFT = 6;
static const int TOP_BORDER = 51;

// native x 0 -> panel column 0, native top (y 906) -> panel row 51
static int16_t panel_col(int16_t x) { return (x * SCALE_MUL) >> SCALE_SHIFT; }

static int16_t panel_row(int16_t y) {
  return TOP_BORDER + (((VISIBLE.y1 - y) * SCALE_MUL) >> SCALE_SHIFT);
}

#ifdef HAL_VIDEO_NATIVE
// native HDMI: VISIBLE onto NATIVE_WIDTH x 480 (square pixels), 788 ->
// rows 0..479 and 1023 -> columns 0..621 as mul >> 16 (0.61 px a unit)
static const uint16_t NATIVE_WIDTH = 622;
static const int16_t NATIVE_X1 = 1023, NATIVE_Y0 = 118, NATIVE_Y1 = 906;
static const int32_t NATIVE_MUL = 39840, NATIVE_SHIFT = 16;

static_assert(((NATIVE_Y1 - NATIVE_Y0) * NATIVE_MUL) >> NATIVE_SHIFT == hal::VIDEO_NATIVE_H - 1,
              "bottom edge on the last row");
static_assert((NATIVE_X1 * NATIVE_MUL) >> NATIVE_SHIFT == NATIVE_WIDTH - 1,
              "right edge on the last column");
static_assert(NATIVE_WIDTH % 2 == 0, "even width");

static int16_t native_col(int16_t x) { return (x * NATIVE_MUL) >> NATIVE_SHIFT; }

static int16_t native_row(int16_t y) { return ((NATIVE_Y1 - y) * NATIVE_MUL) >> NATIVE_SHIFT; }

// map_lines() for native, the glyph tag removed
static uint16_t map_native(vec2d::Line *lines, uint16_t count) {
  uint16_t kept = 0;
  for (uint16_t i = 0; i < count; i++) {
    vec2d::Line l = lines[i];
    l.color &= ~dvg::GLYPH;
    if (!vec2d::clip(l, VISIBLE)) {
      continue;
    }

    l.x0 = native_col(l.x0);
    l.x1 = native_col(l.x1);
    l.y0 = native_row(l.y0);
    l.y1 = native_row(l.y1);
    lines[kept++] = l;
  }
  return kept;
}
#endif

asteroidsBoard::asteroidsBoard(const Game &game)
  : dvgMachine(main_read, main_write), game(game) {
  static_assert(RAM_END <= VRAM_OFS, "Asteroids RAM overlaps VRAM");
#ifdef HAL_VIDEO_NATIVE
  native = true;
  out_width = NATIVE_WIDTH;
#endif
}

void asteroidsBoard::attach(const unsigned char *rom_, const unsigned char *vrom_) {
  rom = rom_;
  vrom = vrom_;
  dvg_mem = dvg::Memory{nullptr, vrom, uint16_t((game.vrom - VRAM) / 2), uint16_t(game.vrom_size / 2), 0, 0};
}

// RAM, VRAM and ROM in the 6502's map, in both mirrors of the 15 bit bus;
// the I/O pages between them go to main_read / main_write
void asteroidsBoard::mapMemory() {
  static const uint32_t MIRROR = ADDR_MASK + 1;
  for (uint32_t base = 0; base < 0x10000; base += MIRROR) {
    cpu_map.mapRead(base + VRAM, base + VRAM + VRAM_SIZE - 1, memory + VRAM_OFS);
    cpu_map.mapWrite(base + VRAM, base + VRAM + VRAM_SIZE - 1, memory + VRAM_OFS);
    cpu_map.mapRead(base + game.vrom, base + game.vrom + game.vrom_size - 1, vrom);
    cpu_map.mapRead(base + game.rom, base + ADDR_MASK, rom);
  }
  mapPlayerRam();
}

// RAMSEL swaps 0x200-0x2ff and 0x300-0x3ff inside the first RAM page:
// mapped only while it is plain memory
void asteroidsBoard::mapPlayerRam() {
  static const uint32_t MIRROR = ADDR_MASK + 1;
  for (uint32_t base = 0; base < 0x10000; base += MIRROR) {
    if (ramsel) {
      cpu_map.unmap(base, base + RAM_END - 1);
      continue;
    }
    cpu_map.mapRead(base, base + RAM_END - 1, memory);
    cpu_map.mapWrite(base, base + RAM_END - 1, memory);
  }
}

void asteroidsBoard::reset() {
  ramsel = false;
  mapMemory();  // before dvgMachine::reset() reads the reset vector
  dvgMachine::reset();
}

void asteroidsBoard::setRamsel(bool on) {
  if (on != ramsel) {
    ramsel = on;
    mapPlayerRam();
  }
}

bool asteroidsBoard::in_game() const {
  return memory[game.players] != 0;
}

uint8_t asteroidsBoard::in0(uint8_t bit) const {
  const unsigned int k = input->buttons_get();
  switch (bit) {
    case IN0_CLOCK_3K: return input_bit(clock_3k());
    case IN0_ACTION: return input_bit(k & (in_game() ? game.action_keys : game.initials_keys));
    case IN0_FIRE: return input_bit(k & BUTTON_FIRE);
  }
  return input_bit(false); // DVG done, diag step, tilt, self test off
}

// Stick as on the portrait panel, the game's controls are relative anyway.
// START may be an action key, so coin and start only reach the game in
// attract mode: such a press must not insert a (virtual) coin.
uint8_t asteroidsBoard::in1(uint8_t bit) const {
  const unsigned int k = input->buttons_get();
  switch (bit) {
    case IN1_COIN: return input_bit(!in_game() && (k & BUTTON_COIN));
    case IN1_START1: return input_bit(!in_game() && (k & BUTTON_START));
    case IN1_THRUST: return input_bit(k & BUTTON_UP);
    case IN1_RIGHT: return input_bit(k & BUTTON_RIGHT);
    case IN1_LEFT: return input_bit(k & BUTTON_LEFT);
  }
  return input_bit(false);
}

uint8_t asteroidsBoard::main_read(m6502_t *cpu, uint16_t a) {
  asteroidsBoard *s = static_cast<asteroidsBoard *>(cpu->user);
  a &= ADDR_MASK;
  if (a < RAM_END) { // mapped unless RAMSEL is set
    if (s->ramsel && a >= PLAYER_RAM) {
      a ^= 0x100;
    }
    return s->memory[a];
  }

  switch (a & ~7) {
    case IN0: return s->in0(a & 7);
    case IN1: return s->in1(a & 7);
    case DSW: return dsw_read(s->game.dsw, a);
  }
  return s->gameRead(a);
}

void asteroidsBoard::main_write(m6502_t *cpu, uint16_t a, uint8_t v) {
  asteroidsBoard *s = static_cast<asteroidsBoard *>(cpu->user);
  a &= ADDR_MASK;
  if (a < RAM_END) { // mapped unless RAMSEL is set
    if (s->ramsel && a >= PLAYER_RAM) {
      a ^= 0x100;
    }
    s->memory[a] = v;
    return;
  }

  uint8_t *snd = s->soundregs + s->game.sound_regs;
  if ((a & ~7) == AUDIO_LATCH) {
    const uint8_t bit = 1 << (a & 7);
    if (v & LATCH_DATA) {
      snd[AST_SND_LATCH] |= bit;
    } else {
      snd[AST_SND_LATCH] &= ~bit;
    }
    s->latchWritten(snd[AST_SND_LATCH]);
    return;
  }

  switch (a) {
    case DVG_GO: s->go(); break;
    case EXPLODE: snd[AST_SND_EXPLODE] = v; break;
    case NOISE_RESET: snd[AST_SND_NOISE_RESET]++; break;
    default: s->gameWrite(a, v); break; // incl. watchdog 0x3400: ignored
  }
}

// Clips lines to the visible area and turns them into panel coordinates,
// keeping only visible ones. Returns their count.
uint16_t asteroidsBoard::map_lines(uint16_t count) {
#ifdef HAL_VIDEO_NATIVE
  if (native) {
    return map_native(work, count);
  }
#endif
  uint16_t kept = 0;
  for (uint16_t i = 0; i < count; i++) {
    vec2d::Line l = work[i];
    if (!vec2d::clip(l, VISIBLE)) {
      continue;
    }

    vec2d::Line &o = work[kept++];
    o.x0 = panel_col(l.x0);
    o.y0 = panel_row(l.y0);
    o.x1 = panel_col(l.x1);
    o.y1 = panel_row(l.y1);
    o.color = l.color;
  }
  return kept;
}

#ifdef LED_PIN
static const uint8_t EXPLODE_VOLUME = 0x3c; // explode register bits 2-5

// Explosions flash, brightness following the explosion volume.
void asteroidsBoard::explosionLeds(CRGB *leds, const CRGB *idle, const CRGB &flash) const {
  ledShow(leds, idle);
  const uint8_t volume = (soundregs[game.sound_regs + AST_SND_EXPLODE] & EXPLODE_VOLUME) >> 2;
  if (volume) {
    fill_solid(leds, NUM_LEDS, CRGB(flash).nscale8(volume * 17));
  }
}
#endif

#endif // GAME_ASTEROIDS || GAME_ASTDELUX
