#include "../../catalog.h"
#ifdef GAME_MHAVOC

#include "mhavoc.h"
#include <algorithm>
#include "mhavoc_rom.h"
#include "mhavoc_avgrom.h"
#include "mhavoc_gamma.h"
#include "mhavoc_vrom.h"

// alpha memory map (MAME mhavoc_state::alpha_map)
enum : uint16_t {
  // paged bank: 0x0200-0x07ff, again at 0x0a00-0x0fff
  BANK_PAGE = 0x0400, // 0x0400-0x07ff: a whole map page
  RAM_HIGH = 0x0800,  // 0x0800-0x09ff
  BANK2 = 0x0a00,
  BANK2_PAGE = 0x0c00,
  RAM_END = 0x1000,
  GAMMA_READ = 0x1000,
  IN0 = 0x1200,
  COLORRAM = 0x1400,  // 0x1400-0x141f
  OUT0 = 0x1600,
  AVG_GO = 0x1640,
  AVG_RESET = 0x16c0,
  ALPHA_IRQ_ACK = 0x1700,
  ROM_PAGE = 0x1740,
  RAM_PAGE = 0x1780,
  GAMMA_WRITE = 0x17c0,
  BETA = 0x1800,      // 0x1800-0x1fff
  PAGED_ROM = 0x2000, // 0x2000-0x3fff
  PAGED_ROM_SIZE = 0x2000,
  PAGED_ROM_OFS = 0x8000, // 4 pages in rom after the fixed 0x8000-0xffff
  MH_VRAM = 0x4000,   // 0x4000-0x4fff
  MH_VRAM_SIZE = 0x1000,
  VROM = 0x5000,      // 0x5000-0x5fff, 0x6000-0x6fff mirrored at 0x7000
  VROM_PAGE = 0x6000,
  VROM_MIRROR = 0x7000,
  ROM = 0x8000,
};
// 0x1680 watchdog: ignored

// gamma memory map (MAME mhavoc_state::gamma_map), decoded on A15-A11
enum : uint16_t {
  GAMMA_RAM_MASK = 0x07ff,
  POKEYS_BASE = 0x2000, // 0x2000-0x27ff
  IN1 = 0x2800,
  ALPHA_READ = 0x3000,
  ROLLER = 0x3800,
  DSW2_IRQ_ACK = 0x4000,
  COIN_COUNTERS = 0x4800,
  ALPHA_WRITE = 0x5000,
  EEPROM = 0x6000, // 0x6000-0x7fff, 512 bytes mirrored
  GAMMA_ROM = 0x8000,
  GAMMA_ROM_MASK = 0x3fff,
};

// IN0 (alpha 0x1200)
enum : uint8_t {
  IN0_AVG_DONE = 0x01,
  IN0_CLOCK_2K4 = 0x02,
  IN0_GAMMA_XMTD = 0x04,
  IN0_GAMMA_RCVD = 0x08,
  IN0_IDLE = 0x30, // diag step, service switch: off
  IN0_COIN_SHIFT = 6,
  COIN_IDLE = 0x03, // left (bit 0), right coin: active low
  COIN_LEFT = 0x01,
};
// IN1 (gamma 0x2800)
enum : uint8_t {
  IN1_ALPHA_XMTD = 0x01,
  IN1_ALPHA_RCVD = 0x02,
  IN1_IDLE = 0x3c, // TIRDY, unused, player 2 buttons
  IN1_SHIELD = 0x40,
  IN1_FIRE = 0x80,
};
// out0 (alpha 0x1600)
enum : uint8_t { OUT0_ROLLER_LIGHT = 0x01, OUT0_GAMMA_RUN = 0x08, OUT0_PLAYER_1 = 0x20 };

// POKEY registers beyond AUDF1..AUDC4 (0-7)
enum : uint8_t { MH_POKEY_AUDCTL = 0x08, MH_POKEY_ALLPOT = 0x08, MH_POKEY_RANDOM = 0x0a, MH_POKEY_SKCTL = 0x0f };
enum : uint8_t { MH_SK_RESET = 0x03, MH_AUDCTL_POLY9 = 0x80 };

// MAME 5k_timer (10 MHz / 2048): every 512 alpha (256 gamma) cycles
static const uint32_t TICK = 512;
static const uint8_t ALPHA_IRQ_COUNT = 0x0c, GAMMA_IRQ_BIT = 0x08;
static const uint32_t ALPHA_CYCLES_PER_FRAME = 41667; // 2.5 MHz / 60 Hz
static const uint32_t SLICE = 128;              // alpha cycles between gamma catch-ups
static const uint32_t CLOCK_2K4_BIT = 0x400;    // MAME clock_r: total cycles bit 10
// AVG 12.096 MHz in alpha cycles (2.5 MHz)
static const uint32_t AVG_CLOCKS_NUM = 25, AVG_CLOCKS_DEN = 121;

// Idle loops, from the MAME dasm of the rev 3 ROMs:
//   gamma 802c: main loop, polls lda #$02 / bit $2800 (alpha received) with
//     the output queue 0556/0557 and the command queue 05da/05db; only the
//     NMI and IRQ handlers fill them. Skipped while both queues are empty
//     (or alpha has not taken the last byte) and no interrupt is due.
//   alpha 821c: lsr $0814 / bcc $821c, waits for the IRQ handler to set
//     0814 bit 0. Skipped while 0814 is 0.
//   alpha 91ca: sbc #$01 / bcs $91ca, delay after gamma commands, 5 cycles
//     a pass. Whole passes that fit the slice are skipped, the last one is
//     stepped (sbc rewrites all flags).
//   alpha 917a: inc $bd / bpl / lda #$04 / bit $1200 / beq $917a, waits for
//     the gamma reply (IN0 gamma transmitted), 17 cycles a pass; $bd counts
//     passes up to a timeout at 0x80. gamma answers between slices only, so
//     whole passes that fit the slice are skipped while $bd stays below
//     0x7f.
static const uint16_t GAMMA_IDLE_PC = 0x802c, ALPHA_WAIT_PC = 0x821c, ALPHA_DELAY_PC = 0x91ca;
static const uint16_t ALPHA_REPLY_PC = 0x917a, ALPHA_REPLY_COUNT = 0x00bd;
static const uint32_t REPLY_PASS_CYCLES = 17;
static const uint8_t REPLY_LAST_PASS = 0x7f;
static const uint16_t GAMMA_OUT_HEAD = 0x0556, GAMMA_OUT_TAIL = 0x0557;
static const uint16_t GAMMA_CMD_HEAD = 0x05da, GAMMA_CMD_TAIL = 0x05db;
static const uint16_t ALPHA_WAIT_FLAG = 0x0814; // in 0800-09ff
static const uint32_t DELAY_PASS_CYCLES = 5;

static bool irq_due(const m6502_t &cpu) {
  return cpu.nmi || (cpu.irq && !(cpu.p & M6502_FI));
}

// AVG word 0 of the beam refresh GO: JSRL 0x1fc4
static const uint8_t REFRESH_LO = 0xe2, REFRESH_HI = 0xaf;

// START presses FIRE (the game has no start button). Without a COIN pin
// input.cpp sends a virtual COIN ~36 frames before START; the game credits
// a coin 30-40 frames after the pulse, so FIRE waits.
static const uint8_t FIRE_FROM = 40, FIRE_TO = 46;

mhavoc::mhavoc()
  : dvgMachine(alpha_read, alpha_write),
    mhavoc_rom(mhavoc_rom_blob),
    mhavoc_avgrom(mhavoc_avgrom_blob),
    mhavoc_gamma(mhavoc_gamma_blob),
    mhavoc_vrom(mhavoc_vrom_blob) {
  static_assert(BANK_LOW_OFS + BANK_LOW_SIZE <= VRAM_OFS, "Major Havoc low RAM overlaps VRAM");
  static_assert(MH_VRAM_SIZE <= MAX_VRAM_SIZE, "Major Havoc VRAM exceeds MAX_VRAM_SIZE");
  static_assert(EEPROM_OFS + EEPROM_SIZE <= RAMSIZE, "Major Havoc RAM does not fit");
  // unpack largest first: Arena first fit puts alpha, gamma and vector ROM
  // in block A, the AVG ROM next to the line buffers in block B
  rom = mhavoc_rom.data();
  avgrom = mhavoc_avgrom.data();
  gamma_rom = mhavoc_gamma.data();
  vrom = mhavoc_vrom.data();

  memset(&gamma, 0, sizeof(gamma));
  gamma.read = gamma_read;
  gamma.write = gamma_write;
  gamma.user = this;
  mhavoc_layout::palette(pal);
#ifdef HAL_VIDEO_NATIVE
  native = true;
  out_width = mhavoc_layout::NATIVE_WIDTH;
#endif
}

// Plain RAM and ROM in the two maps, the rest goes to the handlers. Alpha
// 0800-0bff stays unmapped: fixed RAM and the mirror of 0200-03ff share the
// page.
void mhavoc::mapMemory() {
  cpu_map.mapRead(0, BANK_PAGE - 1, memory);
  cpu_map.mapWrite(0, BANK_PAGE - 1, memory);
  cpu_map.mapRead(BETA, PAGED_ROM - 1, memory + BETA_OFS);
  cpu_map.mapWrite(BETA, PAGED_ROM - 1, memory + BETA_OFS);
  cpu_map.mapRead(MH_VRAM, MH_VRAM + MH_VRAM_SIZE - 1, memory + VRAM_OFS);
  cpu_map.mapWrite(MH_VRAM, MH_VRAM + MH_VRAM_SIZE - 1, memory + VRAM_OFS);
  cpu_map.mapRead(VROM, VROM_PAGE - 1, vrom);
  cpu_map.mapRead(VROM_PAGE, VROM_MIRROR - 1, vrom + (VROM_PAGE - VROM));
  cpu_map.mapRead(VROM_MIRROR, ROM - 1, vrom + (VROM_PAGE - VROM));
  cpu_map.mapRead(ROM, 0xffff, rom);
  mapRomPage();
  mapRamPage();

  // gamma: RAM 4 times in 0000-1fff, ROM twice in 8000-ffff
  for (uint32_t a = 0; a < POKEYS_BASE; a += GAMMA_RAM_MASK + 1) {
    gamma_map.mapRead(a, a + GAMMA_RAM_MASK, memory + GAMMA_RAM_OFS);
    gamma_map.mapWrite(a, a + GAMMA_RAM_MASK, memory + GAMMA_RAM_OFS);
  }
  for (uint32_t a = GAMMA_ROM; a < 0x10000; a += GAMMA_ROM_MASK + 1) {
    gamma_map.mapRead(a, a + GAMMA_ROM_MASK, gamma_rom);
  }
  gamma.map = gamma_map.pages();
}

void mhavoc::mapRomPage() {
  cpu_map.mapRead(PAGED_ROM, PAGED_ROM + PAGED_ROM_SIZE - 1,
                  rom + PAGED_ROM_OFS + rom_page * PAGED_ROM_SIZE);
}

// the bank's upper 1 KB, at both of its addresses
void mhavoc::mapRamPage() {
  uint8_t *upper = memory + BANK_OFS + ram_page * BANK_SIZE;
  cpu_map.mapRead(BANK_PAGE, RAM_HIGH - 1, upper);
  cpu_map.mapWrite(BANK_PAGE, RAM_HIGH - 1, upper);
  cpu_map.mapRead(BANK2_PAGE, RAM_END - 1, upper);
  cpu_map.mapWrite(BANK2_PAGE, RAM_END - 1, upper);
}

void mhavoc::selectRamPage(uint8_t page) {
  if (page == ram_page) {
    return;
  }
  ram_page = page;
  std::swap_ranges(memory + BANK_LOW_OFS, memory + BANK_LOW_OFS + BANK_LOW_SIZE,
                   memory + BANK_SPARE_OFS);
  mapRamPage();
}

void mhavoc::reset() {
  rom_page = ram_page = 0;
  mapMemory(); // before dvgMachine::reset() reads the reset vector
  dvgMachine::reset();
  memset(memory + EEPROM_OFS, 0xff, EEPROM_SIZE); // blank 2804, not persisted
  m6502_reset(&gamma);
  gamma_cycles = 0;
  gamma_debt = 0;
  gamma_held = false;
  alpha_data = gamma_data = 0;
  alpha_rcvd = alpha_xmtd = gamma_rcvd = gamma_xmtd = false;
  player_1 = false;
  out0_value = 0;
  next_tick = TICK;
  alpha_irq_clock = gamma_irq_clock = 0;
  alpha_irq_enable = true;
  avg_state.reset(int32_t(mhavoc_layout::SCREEN.xcenter) << 16,
                  int32_t(mhavoc_layout::SCREEN.ycenter) << 16);
  avg_done_at = 0;
  allpot = 0;
  for (uint8_t n = 0; n < POKEYS; n++) {
    random_base[n] = 0;
  }
  start_timer = 0;
  start_held = false;
}

// MAME cpu_irq_clock: alpha IRQ 12 ticks after its ack, gamma IRQ line =
// counter bit 3
void HAL_HOT_CODE mhavoc::tick() {
  if (alpha_irq_enable && (++alpha_irq_clock & ALPHA_IRQ_COUNT) == ALPHA_IRQ_COUNT) {
    m_cpu.irq = 1;
    alpha_irq_enable = false;
  }
  gamma.irq = (++gamma_irq_clock & GAMMA_IRQ_BIT) ? 1 : 0;
}

// gamma runs at half the alpha clock: gamma_debt counts alpha cycles it
// is behind
void HAL_HOT_CODE mhavoc::step_gamma(uint32_t alpha_cycles) {
  gamma_debt += alpha_cycles;
  if (gamma_held) {
    gamma_cycles += gamma_debt / 2;
    gamma_debt &= 1;
    return;
  }
  while (gamma_debt > 1) {
    if (gamma.pc == GAMMA_IDLE_PC && gamma_idle()) {
      gamma_cycles += gamma_debt / 2;
      gamma_debt &= 1;
      return;
    }
    const int c = m6502_step(&gamma);
    gamma_cycles += c;
    gamma_debt -= 2 * c;
  }
}

bool HAL_HOT_CODE mhavoc::gamma_idle() const {
  const uint8_t *ram = memory + GAMMA_RAM_OFS;
  return !irq_due(gamma) && (!alpha_rcvd || ram[GAMMA_OUT_HEAD] == ram[GAMMA_OUT_TAIL]) &&
         ram[GAMMA_CMD_HEAD] == ram[GAMMA_CMD_TAIL];
}

// Hot alpha routines run natively, about half of the alpha instructions
// in enemy waves (rev 3 ROM, MAME dasm). Leaves:
//   9959: lda #$40 / ldx #$80, then 995d
//   9970: ldy #0 / ora #$70 / tax / tya / jmp 995d
//   995d: ldy #0 / sta ($01),y / iny / txa / sta ($01),y, then 9965
//     (writes an AVG word)
//   9979: ldy #0, then 997b: sty $00, then 997d: A, X to 16 bit
//     $27/$28, $29/$2a (times 4, sign extended), then 9998: writes the
//     AVG vector $29, $2a & 1f, $27, $28 & 1f | $00 & e0, then 9965
//   9965: tya / sec / adc $01 / sta $01 / bcc + / inc $02 / rts
//     (advances the VRAM pointer by Y + 1)
//   c6ec: cmp #$80 / ror a / ror $11 / dey / bpl c6ec / rts
//     (arithmetic shift right of A:$11, Y + 1 times)
//   949f: signed 8x8 multiply of A by $11 via the table at 95bc
//   9056: negates $12:$11
// Object routines, X = object, tables at 0902-0966:
//   b434: Y = $0966 - ($0952,x & 3), then b44e; b448: Y = $0966, then
//     b44e: A:$11 >> Y + 1 (c6ec) into Y:$11, negated (9056) when C was
//     set on entry; a zero $11 becomes 1
//   b628: drops the object ($0952,x = 0, $08a5 - 1) when out of range
//   b655: draws the object: an AVG vector from its position and the
//     scroll at 0900, then four AVG words
// Loops, one pass per call, left to the interpreter where they end:
//   ec3a: one character: the AVG word at 546a,x (X = string byte & 7f) to
//     the VRAM pointer + $11, until a string byte with bit 7
//   a0b7: one slot X of the object loop with nothing to do
// Same registers, flags, memory and cycles as the interpreter. A routine
// runs as one step: the slice may overrun by its length, so a tick and
// its IRQ can land up to that many cycles later. Returns the cycles taken,
// 0 when PC is not at one of the routines.
static const uint16_t MUL_TABLE = 0x95bc;
static const uint8_t OBJECT_X_END = 0xae; // 0952,x stays in 0800-09ff

// alpha memory as the interpreter accesses it: map page, else the handler
uint8_t HAL_HOT_CODE mhavoc::alpha_get(uint16_t a) {
  const uint8_t *page = cpu_map.readPage(a);
  return page ? page[MemMap::offset(a)] : alpha_read(&m_cpu, a);
}

void HAL_HOT_CODE mhavoc::alpha_put(uint16_t a, uint8_t v) {
  uint8_t *page = cpu_map.writePage(a);
  if (page) {
    page[MemMap::offset(a)] = v;
  } else {
    alpha_write(&m_cpu, a, v);
  }
}

// ec3a: lda ($27),y / sta $13 / and #$7f / iny / sty $15 / tax /
// lda $546a,x / ldy $11 / sta ($01),y / iny / lda $546b,x / sta ($01),y /
// iny / sty $11 / ldy $15 / bit $13 / bpl ec3a
uint32_t HAL_HOT_CODE mhavoc::native_text_char() {
  static const uint16_t FONT = 0x546a;
  m6502_t &c = m_cpu;
  uint8_t *zp = memory;
  const uint32_t n = 56 + (zp[0x27] + c.y > 0xff); // page cross
  const uint8_t ch = alpha_get((zp[0x27] | (zp[0x28] << 8)) + c.y);
  zp[0x13] = ch;
  zp[0x15] = c.y + 1;
  c.x = ch & 0x7f;
  uint8_t ofs = zp[0x11];
  alpha_put((zp[1] | (zp[2] << 8)) + ofs++, alpha_get(FONT + c.x));
  c.a = alpha_get(FONT + 1 + c.x);
  alpha_put((zp[1] | (zp[2] << 8)) + ofs++, c.a);
  zp[0x11] = ofs;
  c.y = zp[0x15];
  const uint8_t bits = zp[0x13];
  c.p = (c.p & ~(M6502_FN | M6502_FV | M6502_FZ)) | (bits & (M6502_FN | M6502_FV)) |
        (c.a & bits ? 0 : M6502_FZ);
  const bool last = bits & 0x80;
  c.pc = last ? 0xec5a : 0xec3a;
  return n - last; // bpl not taken
}

// a0b7: stx $0883 / cpx #1 / beq / cpx #$32 / beq a10f / cpx #$4c / bcs a108 /
// lda $03b5,x / bne a10d / cpx #$33 / bcs a10f; a108: lda $052e,x / beq a10f;
// a10d: bpl a112 (work) / a10f: jmp a238: dex / beq / jmp a0b7
uint32_t HAL_HOT_CODE mhavoc::native_idle_slot() {
  m6502_t &c = m_cpu;
  const uint8_t x = c.x;
  if (x <= 1) {
    return 0;
  }
  uint8_t a = c.a;
  bool carry = true;
  uint32_t n = 4 + 2 + 2 + 2 + 3 + 2 + 2 + 3;
  if (x == 0x32) {
    n += 4;
  } else if (x >= 0x4c) {
    a = alpha_get(0x052e + x);
    if (a && !(a & 0x80)) {
      return 0;
    }
    n += 2 + 2 + 4 + 4 + (a ? 2 + 2 : 3) + (0x2e + x > 0xff);
  } else {
    a = alpha_get(0x03b5 + x);
    if (a ? !(a & 0x80) : x < 0x33) {
      return 0;
    }
    carry = !a;
    n += 2 + 2 + 2 + 4 + (a ? 4 + 2 : 2 + 2 + 4) + (0xb5 + x > 0xff);
  }
  memory[RAM_HIGH_OFS + (0x0883 - RAM_HIGH)] = x;
  c.a = a;
  c.x = x - 1;
  c.p = (c.p & ~(M6502_FN | M6502_FZ | M6502_FC)) | (c.x & M6502_FN) | (carry ? M6502_FC : 0);
  return n;
}

uint32_t HAL_HOT_CODE mhavoc::native_alpha() {
  m6502_t &c = m_cpu;
  const uint16_t pc = c.pc;
  switch (pc) {
    case 0x9959: case 0x995d: case 0x9965: case 0x9970: case 0x9979: case 0x997b: case 0x997d:
    case 0x9998: case 0xc6ec: case 0x949f: case 0xb448: case 0xec3a: case 0xa0b7:
      break;
    case 0xb434: case 0xb628: case 0xb655:
      if (c.x >= OBJECT_X_END) {
        return 0;
      }
      break;
    default:
      return 0;
  }
  if (irq_due(c) || (c.p & M6502_FD)) {
    return 0;
  }
  if (pc == 0xec3a) {
    return native_text_char();
  }
  if (pc == 0xa0b7) {
    return native_idle_slot();
  }
  uint8_t *zp = memory; // alpha 0x0000-0x01ff
  uint8_t *objects = memory + RAM_HIGH_OFS; // alpha 0x0800-0x09ff
  const uint16_t OBJECTS = RAM_HIGH;
  const uint8_t NZ = M6502_FN | M6502_FZ, NZC = NZ | M6502_FC, NZCV = NZC | M6502_FV;
  auto nz = [](uint8_t v) -> uint8_t { return (v & M6502_FN) | (v ? 0 : M6502_FZ); };
  // binary adc, D is clear: carry and overflow flags of a + v + carry
  auto adc = [](uint8_t a, uint8_t v, uint8_t carry, uint8_t &flags) -> uint8_t {
    const uint16_t t = a + v + carry;
    const uint8_t r = t;
    flags = (t > 0xff ? M6502_FC : 0) | ((~(a ^ v) & (a ^ r) & 0x80) ? M6502_FV : 0);
    return r;
  };
  uint32_t n = 6; // rts

  auto put = [&](uint16_t a, uint8_t v) { alpha_put(a, v); };

  auto php = [&]() {
    zp[0x100 | c.sp--] = c.p | M6502_FB | M6502_FU;
    n += 3;
  };
  auto plp = [&]() {
    c.p = (zp[0x100 | ++c.sp] | M6502_FU) & ~M6502_FB;
    n += 4;
  };
  // jsr at `at` into a native routine and its rts: the return address
  // stays on the stack below SP
  auto call = [&](uint16_t at) {
    const uint16_t ret = at + 2;
    zp[0x100 | c.sp] = ret >> 8;
    zp[0x100 | uint8_t(c.sp - 1)] = ret;
    n += 6 + 6;
  };
  auto advance = [&]() HAL_HOT_CODE { // 9965
    uint8_t f;
    const uint8_t r = adc(c.y, zp[1], 1, f);
    zp[1] = r;
    c.a = r;
    c.p = (c.p & ~NZCV) | f | nz(r);
    n += 2 + 2 + 3 + 3;
    if (f & M6502_FC) {
      zp[2]++;
      c.p = (c.p & ~NZ) | nz(zp[2]);
      n += 2 + 5;
    } else {
      n += 3;
    }
  };
  auto vram_word = [&]() HAL_HOT_CODE { // 995d
    const uint16_t ptr = zp[1] | (zp[2] << 8);
    put(ptr, c.a);
    put(ptr + 1, c.x);
    c.y = 1;
    n += 2 + 6 + 2 + 2 + 6;
    advance();
  };
  auto vector = [&]() HAL_HOT_CODE { // 9998
    const uint16_t ptr = zp[1] | (zp[2] << 8);
    put(ptr, zp[0x29]);
    put(ptr + 1, zp[0x2a] & 0x1f);
    put(ptr + 2, zp[0x27]);
    put(ptr + 3, ((zp[0x28] ^ zp[0]) & 0x1f) ^ zp[0]);
    c.x = 0x27;
    c.y = 3;
    n += 63;
    advance();
  };
  auto shift_right = [&]() HAL_HOT_CODE { // c6ec
    uint8_t a = c.a, m = zp[0x11], y = c.y, carry;
    for (;;) {
      carry = a >> 7; // cmp #$80
      const uint8_t na = (a >> 1) | (carry << 7); // ror a
      carry = a & 1;
      a = na;
      const uint8_t nm = (m >> 1) | (carry << 7); // ror $11
      carry = m & 1;
      m = nm;
      y--;
      if (y & 0x80) {
        n += 2 + 2 + 5 + 2 + 2;
        break;
      }
      n += 2 + 2 + 5 + 2 + 3;
    }
    c.a = a;
    c.y = y;
    zp[0x11] = m;
    c.p = (c.p & ~NZC) | nz(y) | carry;
  };
  auto negate = [&]() HAL_HOT_CODE { // 9056
    uint8_t f;
    zp[0x11] = adc(0, zp[0x11] ^ 0xff, 1, f);
    c.a = zp[0x12] = adc(0, zp[0x12] ^ 0xff, f & M6502_FC, f);
    c.p = (c.p & ~NZCV) | f | nz(c.a);
    n += 2 + 2 + 3 + 3 + 2 + 3 + 3;
  };
  auto scale = [&]() HAL_HOT_CODE { // b44e, after php
    call(0xb44e);
    shift_right();
    zp[0x12] = c.a;
    c.y = c.a;
    n += 3 + 2 + 3; // sta $12 / tay / lda $11
    if (zp[0x11]) {
      n += 3;
    } else {
      zp[0x11] = 1;
      n += 2 + 2 + 3;
    }
    c.a = zp[0x11];
    plp();
    if (!(c.p & M6502_FC)) {
      n += 3;
      return;
    }
    call(0xb45f);
    negate();
    c.y = c.a;
    c.a = zp[0x11];
    c.p = (c.p & ~NZ) | nz(c.a);
    n += 2 + 2 + 3;
  };

  switch (pc) {
    case 0x9979:
      c.y = 0;
      n += 2;
      // fall through
    case 0x997b:
      zp[0] = c.y;
      n += 3;
      // fall through
    case 0x997d: {
      // ldy #0 / asl a / bcc + / dey / sty $28 / asl a / rol $28 / sta $27,
      // then the same with X into $29/$2a
      auto widen = [&n](uint8_t v, uint8_t &lo, uint8_t &hi) {
        const uint8_t sign = v & 0x80 ? 0xff : 0x00;
        n += 2 + 2 + (sign ? 2 + 2 : 3) + 3 + 2 + 5 + 3;
        hi = uint8_t(sign << 1) | ((v >> 6) & 1);
        lo = v << 2;
      };
      widen(c.a, zp[0x27], zp[0x28]);
      n += 2; // txa
      widen(c.x, zp[0x29], zp[0x2a]);
    }
      // fall through
    case 0x9998:
      vector();
      break;
    case 0x9970:
      c.x = c.a | 0x70;
      c.a = 0;
      n += 2 + 2 + 2 + 2 + 3;
      vram_word();
      break;
    case 0x9959:
      c.a = 0x40;
      c.x = 0x80;
      n += 2 + 2;
      // fall through
    case 0x995d:
      vram_word();
      break;
    case 0x9965:
      advance();
      break;
    case 0xc6ec:
      shift_right();
      break;
    case 0x949f: {
      const uint8_t *table = rom + (MUL_TABLE - ROM);
      const uint8_t a0 = c.a, m = zp[0x11];
      const uint8_t p = (c.p & ~NZ) | nz(a0); // tax
      memory[0x100 | c.sp] = p | M6502_FB | M6502_FU; // php
      const uint8_t x1 = (a0 >> 4) | (m & 0xf0);
      const uint8_t x2 = uint8_t(a0 << 4) | (m & 0x0f);
      const uint8_t y = (a0 & 0x0f) | (m & 0xf0);
      const uint8_t x3 = (a0 & 0xf0) | (m & 0x0f);
      // lda $95bc,x / adc $95bc,y cross a page from index 0x44
      n += 138 + (x1 >= 0x44) + (x2 >= 0x44) + (x3 >= 0x44) + (y >= 0x44);
      zp[0x14] = table[x1];
      uint8_t f;
      const uint8_t x = adc(table[x3], table[y], 0, f);
      zp[0x17] = uint8_t((f & M6502_FC) << 7 | x >> 1) >> 3; // ror a / lsr x3
      zp[0x13] = adc(uint8_t(x << 4), table[x2], 0, f);
      uint8_t a = adc(zp[0x14], zp[0x17], f & M6502_FC, f);
      c.p = (p | M6502_FU) & ~M6502_FB; // plp
      if (c.p & M6502_FN) {
        a = adc(a, m ^ 0xff, 1, f); // sec / sbc $11
        c.p = (c.p & ~NZCV) | f | nz(a);
        n += 2 + 2 + 3 + 3;
      } else {
        n += 3 + 3;
      }
      zp[0x14] = a;
      c.a = a;
      c.x = x;
      c.y = y;
      break;
    }
    case 0xb434: {
      // sty $11 / php / pha / lda $0952,x / and #3 / eor #$ff / sec /
      // adc $0966 / tay / pla / jmp b44e
      zp[0x11] = c.y;
      php();
      zp[0x100 | c.sp] = c.a;
      uint8_t f;
      c.y = adc((objects[0x0952 - OBJECTS + c.x] & 3) ^ 0xff, objects[0x0966 - OBJECTS], 1, f);
      n += 3 + 3 + 4 + 2 + 2 + 2 + 4 + 2 + 4 + 3;
      scale();
      break;
    }
    case 0xb448:
      // sty $11 / ldy $0966 / php
      zp[0x11] = c.y;
      c.y = objects[0x0966 - OBJECTS];
      c.p = (c.p & ~NZ) | nz(c.y);
      n += 3 + 4;
      php();
      scale();
      break;
    case 0xb628: {
      // php / bit $0967 / bmi / plp; with bit 7 of $0967 in range while
      // $0916,x | $093e,x is not zero
      const uint8_t a = c.a;
      php();
      n += 4 + 2 + (objects[0x0967 - OBJECTS] & 0x80 ? 1 : 0);
      plp();
      bool drop;
      if (objects[0x0967 - OBJECTS] & 0x80) {
        c.a = objects[0x0916 - OBJECTS + c.x] | objects[0x093e - OBJECTS + c.x];
        c.p = (c.p & ~NZ) | nz(c.a);
        drop = !c.a;
        n += 4 + 4 + (drop ? 3 : 2);
      } else {
        // A negative: in range from $fa (bcc / jmp), else below 6 (bcs)
        const uint8_t limit = c.p & M6502_FN ? 0xfa : 0x06;
        c.p = (c.p & ~NZC) | nz(a - limit) | (a >= limit ? M6502_FC : 0);
        if (limit == 0xfa) {
          drop = a < limit;
          n += 2 + 2 + (drop ? 3 : 2 + 3);
        } else {
          drop = a >= limit;
          n += 3 + 2 + (drop ? 3 : 2);
        }
        if (!drop) {
          c.a = 1;
          c.p &= ~NZ;
          n += 2;
        }
      }
      if (drop) {
        objects[0x08a5 - OBJECTS]--;
        objects[0x0952 - OBJECTS + c.x] = 0;
        c.a = 0;
        c.p = (c.p & ~NZ) | M6502_FZ;
        n += 6 + 2 + 5;
      }
      break;
    }
    case 0xb655: {
      // lda $0902,x / sta $27 / lda $0916,x / sta $28 / lda $092a,x / clc /
      // adc $0900 / sta $29 / lda $093e,x / pha / adc $0901 / sta $2a
      const uint8_t x = c.x;
      zp[0x27] = objects[0x0902 - OBJECTS + x];
      zp[0x28] = objects[0x0916 - OBJECTS + x];
      uint8_t f;
      zp[0x29] = adc(objects[0x092a - OBJECTS + x], objects[0x0900 - OBJECTS], 0, f);
      const uint8_t dy = objects[0x093e - OBJECTS + x];
      zp[0x100 | c.sp--] = dy;
      zp[0x2a] = adc(dy, objects[0x0901 - OBJECTS], f & M6502_FC, f);
      n += 4 + 3 + 4 + 3 + 4 + 2 + 4 + 3 + 4 + 3 + 4 + 3;
      call(0xb671); // 9959
      c.a = 0x40;
      c.x = 0x80;
      n += 2 + 2;
      vram_word();
      call(0xb678); // lda #$58 / ldx #$73 / jsr 995d
      c.a = 0x58;
      c.x = 0x73;
      n += 2 + 2;
      vram_word();
      call(0xb67f); // lda #0 / sta $00 / jsr 9998
      zp[0] = 0;
      n += 2 + 3;
      vector();
      // pla / bpl + / eor #$ff / + asl a x4 / adc #$47 / ldx #$6a / jsr 995d
      uint8_t a = zp[0x100 | ++c.sp];
      n += 4 + (a & 0x80 ? 2 + 2 : 3);
      if (a & 0x80) {
        a ^= 0xff;
      }
      const uint8_t carry = (a >> 4) & 1; // last asl
      c.a = adc(uint8_t(a << 4), 0x47, carry, f);
      c.x = 0x6a;
      n += 2 + 2 + 2 + 2 + 2 + 2;
      call(0xb68f);
      vram_word();
      call(0xb696); // lda #0 / ldx #$72 / jsr 995d
      c.a = 0x00;
      c.x = 0x72;
      n += 2 + 2;
      vram_word();
      // lda #$69 / ldx #$b0 / jmp 995d
      c.a = 0x69;
      c.x = 0xb0;
      n += 2 + 2 + 3;
      vram_word();
      break;
    }
  }
  // rts
  const uint8_t lo = memory[0x100 | uint8_t(c.sp + 1)];
  const uint8_t hi = memory[0x100 | uint8_t(c.sp + 2)];
  c.sp += 2;
  c.pc = (lo | (hi << 8)) + 1;
  return n;
}

// Alpha pages holding a native routine or an idle loop: skip_alpha checks
// the PC against them only there, one table lookup per instruction
// elsewhere
static constexpr uint32_t page_bit(uint8_t page, uint8_t w) {
  return page >> 5 == w ? 1u << (page & 31) : 0;
}
static constexpr uint32_t trap_pages(uint8_t w) {
  return page_bit(0x82, w) | page_bit(0x91, w) | page_bit(0x94, w) | page_bit(0x99, w) |
         page_bit(0xa0, w) | page_bit(0xb4, w) | page_bit(0xb6, w) | page_bit(0xc6, w) |
         page_bit(0xec, w);
}
static HAL_FAST_DATA const uint32_t TRAP_PAGES[8] = {trap_pages(0), trap_pages(1), trap_pages(2),
                                                 trap_pages(3), trap_pages(4), trap_pages(5),
                                                 trap_pages(6), trap_pages(7)};

static inline bool trap_page(uint16_t pc) {
  const uint8_t page = pc >> 8;
  return TRAP_PAGES[page >> 5] & (1u << (page & 31));
}

// native routines (see native_alpha) and alpha idle loops (see
// ALPHA_WAIT_PC); returns true when the slice is done
bool HAL_HOT_CODE mhavoc::skip_alpha(uint32_t slice_end) {
  if (!trap_page(m_cpu.pc)) {
    return false;
  }
  while (const uint32_t n = native_alpha()) {
    cycles += n;
    if ((int32_t)(cycles - slice_end) >= 0) {
      return true;
    }
  }
  if (m_cpu.pc == ALPHA_WAIT_PC) {
    if (!irq_due(m_cpu) && !memory[RAM_HIGH_OFS + ALPHA_WAIT_FLAG - RAM_HIGH]) {
      cycles = slice_end;
      return true;
    }
  } else if (m_cpu.pc == ALPHA_DELAY_PC && !(m_cpu.p & M6502_FD) && !irq_due(m_cpu)) {
    const uint32_t fit = (slice_end - cycles) / DELAY_PASS_CYCLES;
    const uint8_t passes = fit < m_cpu.a ? fit : m_cpu.a;
    m_cpu.a -= passes;
    cycles += passes * DELAY_PASS_CYCLES;
  } else if (m_cpu.pc == ALPHA_REPLY_PC && !gamma_xmtd && !irq_due(m_cpu)) {
    uint8_t &count = memory[ALPHA_REPLY_COUNT];
    if (count < REPLY_LAST_PASS) {
      const uint32_t fit = (slice_end - cycles) / REPLY_PASS_CYCLES;
      const uint8_t passes = fit < uint8_t(REPLY_LAST_PASS - count) ? fit : REPLY_LAST_PASS - count;
      count += passes;
      cycles += passes * REPLY_PASS_CYCLES;
    }
  }
  return false;
}

void mhavoc::control_input() {
  keys = input->buttons_get();
  roller.step((keys & BUTTON_RIGHT) ? 1 : (keys & BUTTON_LEFT) ? -1 : 0);
  const bool start = keys & BUTTON_START;
  if (start && !start_held) {
    start_timer = 1;
  } else if (start_timer && ++start_timer > FIRE_TO) {
    start_timer = 0;
  }
  start_held = start;
}

void HAL_HOT_CODE mhavoc::run_frame() {
  control_input();
  const uint32_t end = cycles + ALPHA_CYCLES_PER_FRAME;
  while ((int32_t)(cycles - end) < 0) {
    uint32_t slice_end = cycles + SLICE;
    if ((int32_t)(slice_end - end) > 0) {
      slice_end = end;
    }
    const uint32_t from = cycles;
    while ((int32_t)(cycles - slice_end) < 0 && !skip_alpha(slice_end)) {
      cycles += m6502_step(&m_cpu);
    }
    step_gamma(cycles - from);
    while ((int32_t)(cycles - next_tick) >= 0) {
      tick();
      next_tick += TICK;
    }
  }
}

// 0800-0bff, the RAM page without a map entry
uint8_t *HAL_HOT_CODE mhavoc::alpha_ram(uint16_t a) {
  if (a < BANK2) {
    return memory + RAM_HIGH_OFS + (a - RAM_HIGH);
  }
  return memory + BANK_LOW_OFS + (a - BANK2);
}

uint8_t HAL_HOT_CODE mhavoc::in0() const {
  uint8_t coin = COIN_IDLE;
  if (keys & BUTTON_COIN) {
    coin &= ~COIN_LEFT;
  }
  const uint8_t high = player_1 ? MHAVOC_SERVICE : coin;
  return IN0_IDLE | (high << IN0_COIN_SHIFT) |
         ((int32_t)(cycles - avg_done_at) >= 0 ? IN0_AVG_DONE : 0) |
         ((cycles & CLOCK_2K4_BIT) ? 0 : IN0_CLOCK_2K4) |
         (gamma_xmtd ? IN0_GAMMA_XMTD : 0) | (gamma_rcvd ? IN0_GAMMA_RCVD : 0);
}

uint8_t HAL_HOT_CODE mhavoc::in1() const {
  uint8_t v = IN1_IDLE | IN1_SHIELD | IN1_FIRE;
  if ((keys & (BUTTON_FIRE | BUTTON_A)) || (start_timer >= FIRE_FROM && start_timer <= FIRE_TO)) {
    v &= ~IN1_FIRE;
  }
  if (keys & (BUTTON_DOWN | BUTTON_B)) {
    v &= ~IN1_SHIELD;
  }
  return v | (alpha_xmtd ? IN1_ALPHA_XMTD : 0) | (alpha_rcvd ? IN1_ALPHA_RCVD : 0);
}

// MAME out_0_w: gamma held in reset while bit 3 is low
void mhavoc::out0(uint8_t v) {
  out0_value = v;
  player_1 = v & OUT0_PLAYER_1;
  const bool held = !(v & OUT0_GAMMA_RUN);
  if (held) {
    alpha_rcvd = alpha_xmtd = gamma_rcvd = gamma_xmtd = false;
  } else if (gamma_held) {
    m6502_reset(&gamma);
  }
  gamma_held = held;
}

uint8_t HAL_HOT_CODE mhavoc::alpha_read(m6502_t *cpu, uint16_t a) {
  mhavoc *m = static_cast<mhavoc *>(cpu->user);
  if (a < RAM_END) {
    return *m->alpha_ram(a);
  }
  if ((a & ~0x1f) == COLORRAM) {
    return m->memory[COLOR_OFS + (a & 0x1f)];
  }
  switch (a) {
    case GAMMA_READ:
      m->alpha_rcvd = true;
      m->gamma_xmtd = false;
      return m->gamma_data;
    case IN0: return m->in0();
  }
  return 0;
}

void HAL_HOT_CODE mhavoc::alpha_write(m6502_t *cpu, uint16_t a, uint8_t v) {
  mhavoc *m = static_cast<mhavoc *>(cpu->user);
  if (a < RAM_END) {
    *m->alpha_ram(a) = v;
    return;
  }
  if ((a & ~0x1f) == COLORRAM) {
    m->memory[COLOR_OFS + (a & 0x1f)] = v;
    return;
  }
  switch (a) {
    case OUT0: m->out0(v); break;
    case AVG_GO:
      // the IRQ handler (0x8781) patches VRAM word 0 to JSRL 0x1fc4 (a
      // ROM routine without lines) and GOs while the AVG idles: the
      // beam refresh keeps the last game list on screen
      if (m->memory[VRAM_OFS] == REFRESH_LO && m->memory[VRAM_OFS + 1] == REFRESH_HI) {
        m->decode_frame(nullptr);
      } else {
        m->go();
      }
      break;
    case AVG_RESET:
      // MAME mhavoc_vgrst: halts the AVG
      m->avg_state.scale = m->avg_state.bin_scale = m->avg_state.color = 0;
      m->avg_state.sparkle = false;
      m->avg_done_at = m->cycles;
      break;
    case ALPHA_IRQ_ACK:
      m->m_cpu.irq = 0;
      m->alpha_irq_clock = 0;
      m->alpha_irq_enable = true;
      break;
    case ROM_PAGE:
      m->rom_page = v & 3;
      m->mapRomPage();
      break;
    case RAM_PAGE:
      m->selectRamPage(v & 1);
      break;
    case GAMMA_WRITE:
      // MAME delayed_gamma_w: latch and NMI
      m->gamma_rcvd = false;
      m->alpha_xmtd = true;
      m->alpha_data = v;
      m->gamma.nmi = 1;
      break;
  }
}

bool HAL_HOT_CODE mhavoc::pokey_running(uint8_t n) const {
  return soundregs[n * Pokey::REG_COUNT + Pokey::REG_SKCTL] & MH_SK_RESET;
}

// ALLPOT: POKEY 0 reads DSW1 (MAME allpot_r) while running, else the
// last value; the other POKEYs have no pots
uint8_t HAL_HOT_CODE mhavoc::pokey_read(uint8_t n, uint8_t reg) {
  if (reg == MH_POKEY_ALLPOT) {
    if (n) {
      return 0;
    }
    if (pokey_running(0)) {
      allpot = MHAVOC_DSW1 | (input->demoSoundsOff() ? MHAVOC_DSW1_DEMO_SOUNDS_OFF : 0);
    }
    return allpot;
  }
  if (reg == MH_POKEY_RANDOM) {
    const bool poly9 = soundregs[n * Pokey::REG_COUNT + Pokey::REG_AUDCTL] & MH_AUDCTL_POLY9;
    return Pokey::random(pokey_running(n) ? gamma_cycles - random_base[n] : 0, poly9);
  }
  return 0;
}

void HAL_HOT_CODE mhavoc::pokey_write(uint8_t n, uint8_t reg, uint8_t v) {
  uint8_t *regs = soundregs + n * Pokey::REG_COUNT;
  if (reg <= MH_POKEY_AUDCTL) {
    regs[reg] = v;
  } else if (reg == MH_POKEY_SKCTL) {
    if (!pokey_running(n) && (v & MH_SK_RESET)) {
      random_base[n] = gamma_cycles;
    }
    regs[Pokey::REG_SKCTL] = v;
  }
}

// MAME quad_pokeyn_r/w: A0-A2 register, A3-A4 chip, A5 register bit 3
static uint8_t pokey_chip(uint16_t a) { return (a >> 3) & 3; }
static uint8_t pokey_reg(uint16_t a) { return (a & 7) | ((a & 0x20) >> 2); }

uint8_t HAL_HOT_CODE mhavoc::gamma_read(m6502_t *cpu, uint16_t a) {
  mhavoc *m = static_cast<mhavoc *>(cpu->user);
  switch (a & 0xf800) {
    case POKEYS_BASE: return m->pokey_read(pokey_chip(a), pokey_reg(a));
    case IN1: return m->in1();
    case ALPHA_READ:
      m->gamma_rcvd = true;
      m->alpha_xmtd = false;
      return m->alpha_data;
    case ROLLER: return ~m->roller.count(); // MAME PORT_REVERSE
    case DSW2_IRQ_ACK: return MHAVOC_DSW2;
  }
  if ((a & 0xe000) == EEPROM) {
    return m->memory[EEPROM_OFS + (a & (EEPROM_SIZE - 1))];
  }
  return 0;
}

void HAL_HOT_CODE mhavoc::gamma_write(m6502_t *cpu, uint16_t a, uint8_t v) {
  mhavoc *m = static_cast<mhavoc *>(cpu->user);
  if ((a & 0xe000) == EEPROM) {
    m->memory[EEPROM_OFS + (a & (EEPROM_SIZE - 1))] = v;
    return;
  }
  switch (a & 0xf800) {
    case POKEYS_BASE: m->pokey_write(pokey_chip(a), pokey_reg(a), v); break;
    case DSW2_IRQ_ACK:
      m->gamma.irq = 0;
      m->gamma_irq_clock = 0;
      break;
    case ALPHA_WRITE:
      m->alpha_rcvd = false;
      m->gamma_xmtd = true;
      m->gamma_data = v;
      break;
  }
  // 0x4800 coin counters: ignored
}

avg::Memory mhavoc::avg_memory() const {
  return avg::Memory{memory + VRAM_OFS, MH_VRAM_SIZE, vrom, MH_VRAM_SIZE, 0x1000,
                     mhavoc_layout::GLYPH_LO, mhavoc_layout::GLYPH_HI, avg::MHAVOC,
                     memory + COLOR_OFS, avgrom
#ifdef HAL_VIDEO_NATIVE
                     , native, uint8_t(native ? mhavoc_layout::NATIVE_FRAC : 0)
#endif
  };
}

uint16_t HAL_HOT_CODE mhavoc::decode_frame(const uint8_t *) {
  const uint16_t count = avg::decode(avg_memory(), avg_state, work, MAX_LINES);
  avg_done_at = cycles + avg_state.draw_clocks * AVG_CLOCKS_NUM / AVG_CLOCKS_DEN;
  return count;
}

// small text grows: unreadable on 240 columns at the monitor's size
uint16_t HAL_HOT_CODE mhavoc::map_lines(uint16_t count) {
#ifdef HAL_VIDEO_NATIVE
  if (native) {
    // text at its own size: only the glyph tag goes
    for (uint16_t i = 0; i < count; i++) {
      work[i].color &= ~avg::GLYPH;
    }
    return bwidow_layout::map(mhavoc_layout::SCREEN_NATIVE, work, count, 0);
  }
#endif
  mhavoc_layout::enlarge_text(work, count);
  return bwidow_layout::map(mhavoc_layout::SCREEN, work, count, 0);
}

#ifdef LED_PIN
// logo colors: yellow outline, orange, red inner line
static constexpr CRGB MHAVOC_LED_YELLOW(0xffca00), MHAVOC_LED_ORANGE(0xff7b00), MHAVOC_LED_RED(0xff0000);
static const uint8_t LED_MIDDLE = NUM_LEDS / 2;

const CRGB mhavoc::MENU_LEDS[NUM_LEDS] = {
    MHAVOC_LED_RED, MHAVOC_LED_ORANGE, MHAVOC_LED_YELLOW, MHAVOC_LED_YELLOW,
    MHAVOC_LED_YELLOW, MHAVOC_LED_ORANGE, MHAVOC_LED_RED};

// the roller light (out0 bit 0) lights the middle LED white
void mhavoc::gameLeds(CRGB *leds) {
  ledShow(leds, MENU_LEDS);
  if (out0_value & OUT0_ROLLER_LIGHT) {
    leds[LED_MIDDLE] = CRGB::White;
  }
}
#endif

#endif // GAME_MHAVOC
