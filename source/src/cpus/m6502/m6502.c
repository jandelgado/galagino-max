#include "m6502.h"
#include <string.h>

#define FC M6502_FC
#define FZ M6502_FZ
#define FI M6502_FI
#define FD M6502_FD
#define FB M6502_FB
#define FU M6502_FU
#define FV M6502_FV
#define FN M6502_FN

const MemPages m6502_no_map = {{0}};

/* -Os (framework flags) would leave the per byte accesses as calls */
#define M6502_INLINE inline __attribute__((always_inline))

// mapped page: the byte itself, else the machine's hook
static M6502_INLINE uint8_t m6502_rd(m6502_t *cpu, uint16_t a) {
    const uint8_t *page = cpu->map->read[a >> MEM_PAGE_SHIFT];
    return page ? page[a & MEM_PAGE_MASK] : cpu->read(cpu, a);
}

// opcode byte: the fetch hook wins (decrypted opcodes), then the map
static M6502_INLINE uint8_t m6502_fetch(m6502_t *cpu, uint16_t a) {
    if (cpu->fetch) {
        return cpu->fetch(cpu, a);
    }
    const uint8_t *page = cpu->map->fetch[a >> MEM_PAGE_SHIFT];
    return page ? page[a & MEM_PAGE_MASK] : cpu->read(cpu, a);
}

/* One copy each, in RAM with the step */
#define M6502_HELPER static M6502_IRAM __attribute__((noinline))
#ifdef M6502_NO_IRAM
#define M6502_TABLE
#else
#define M6502_TABLE HAL_FAST_DATA
#endif

static M6502_INLINE void m6502_wr_inline(m6502_t *cpu, uint16_t a, uint8_t v) {
    uint8_t *page = cpu->map->write[a >> MEM_PAGE_SHIFT];
    if (page) {
        page[a & MEM_PAGE_MASK] = v;
        return;
    }
    cpu->write(cpu, a, v);
}

M6502_HELPER void m6502_wr(m6502_t *cpu, uint16_t a, uint8_t v) {
    m6502_wr_inline(cpu, a, v);
}

/* low byte first; both bytes from one page lookup unless they are split */
M6502_HELPER uint16_t rd16(m6502_t *cpu, uint16_t addr) {
    const uint8_t *page = cpu->map->read[addr >> MEM_PAGE_SHIFT];
    const uint16_t ofs = addr & MEM_PAGE_MASK;
    if (page && ofs != MEM_PAGE_MASK) {
        return (uint16_t)(page[ofs] | (page[ofs + 1] << 8));
    }

    const uint8_t lo = m6502_rd(cpu, addr);
    return (uint16_t)(lo | (m6502_rd(cpu, (uint16_t)(addr + 1)) << 8));
}

/* JMP ($xxFF) 6502 page-wrap bug */
static M6502_INLINE uint16_t rd16_bug(m6502_t *cpu, uint16_t addr) {
    const uint16_t hi_addr = (addr & 0xFF00) | ((addr + 1) & 0x00FF);
    const uint8_t lo = m6502_rd(cpu, addr);
    return (uint16_t)(lo | (m6502_rd(cpu, hi_addr) << 8));
}

static M6502_INLINE void push(m6502_t *cpu, uint8_t v) {
    m6502_wr(cpu, 0x0100 | cpu->sp, v);
    cpu->sp--;
}

static M6502_INLINE uint8_t pop(m6502_t *cpu) {
    cpu->sp++;
    return m6502_rd(cpu, 0x0100 | cpu->sp);
}

/* flags are computed without branches and P is written once */
static M6502_INLINE void set_p(m6502_t *cpu, uint8_t clear, uint8_t set) {
    cpu->p = (cpu->p & ~clear) | set;
}

static M6502_INLINE uint8_t nz(uint8_t v) {
    return (v & FN) | (v ? 0 : FZ);
}

// Decimal-mode ADC/SBC: algoritmo portato 1:1 da py65 (devices/mpu6502.py,
// opADC/opSBC), gia' usato/verificato negli harness offline del progetto
// (harness_boot.py ecc.) -- NON una derivazione originale, stessa fonte
// affidabile. Necessario perche' Burger Time usa SED per la matematica BCD
// del punteggio: senza correzione decimale un riporto di cifra (es. 90+10)
// produce 0xA0 in binario puro invece di 0x00 con riporto, e il byte finisce
// come indice tile 0xA = lettera 'A' invece della cifra corretta.
static __attribute__((noinline)) void adc_decimal(m6502_t *cpu, uint8_t v) {
    uint8_t a = cpu->a;
    uint8_t carry_in = cpu->p & FC;
    int halfcarry = 0, decimalcarry = 0, adjust0 = 0, adjust1 = 0;
    int nibble0 = (v & 0xF) + (a & 0xF) + carry_in;
    if (nibble0 > 9) { adjust0 = 6; halfcarry = 1; }
    int nibble1 = ((v >> 4) & 0xF) + ((a >> 4) & 0xF) + halfcarry;
    if (nibble1 > 9) { adjust1 = 6; decimalcarry = 1; }
    nibble0 &= 0xF;
    nibble1 &= 0xF;
    uint8_t aluresult = (uint8_t)((nibble1 << 4) | nibble0);
    nibble0 = (nibble0 + adjust0) & 0xF;
    nibble1 = (nibble1 + adjust1) & 0xF;
    cpu->p &= ~(FC|FV|FN|FZ);
    if (aluresult == 0) cpu->p |= FZ;
    else cpu->p |= (aluresult & FN);
    if (decimalcarry) cpu->p |= FC;
    if ((~(a ^ v) & (a ^ aluresult) & 0x80)) cpu->p |= FV;
    cpu->a = (uint8_t)((nibble1 << 4) | nibble0);
}

static __attribute__((noinline)) void sbc_decimal(m6502_t *cpu, uint8_t v) {
    uint8_t a = cpu->a;
    uint8_t carry_in = cpu->p & FC;
    int halfcarry = 1, decimalcarry = 0, adjust0 = 0, adjust1 = 0;
    int nibble0 = (a & 0xF) + (~v & 0xF) + carry_in;
    if (nibble0 <= 0xF) { halfcarry = 0; adjust0 = 10; }
    int nibble1 = ((a >> 4) & 0xF) + ((~v >> 4) & 0xF) + halfcarry;
    if (nibble1 <= 0xF) adjust1 = 10 << 4;
    int aluresult = a + (uint8_t)(~v) + carry_in;
    if (aluresult > 0xFF) decimalcarry = 1;
    aluresult &= 0xFF;
    nibble0 = (aluresult + adjust0) & 0xF;
    nibble1 = ((aluresult + adjust1) >> 4) & 0xF;
    cpu->p &= ~(FC|FZ|FN|FV);
    if (aluresult == 0) cpu->p |= FZ;
    else cpu->p |= (aluresult & FN);
    if (decimalcarry) cpu->p |= FC;
    if (((a ^ v) & (a ^ aluresult) & 0x80)) cpu->p |= FV;
    cpu->a = (uint8_t)((nibble1 << 4) | nibble0);
}

static M6502_INLINE void adc_binary(m6502_t *cpu, uint8_t v) {
    const uint8_t a = cpu->a;
    const uint32_t r = (uint32_t)a + v + (cpu->p & FC);
    cpu->a = (uint8_t)r;
    set_p(cpu, FC | FV | FN | FZ,
          nz((uint8_t)r) | (r >> 8) | (((~(a ^ v) & (a ^ r)) >> 1) & FV));
}

M6502_HELPER void do_adc(m6502_t *cpu, uint8_t v) {
    if ((cpu->p & FD) && !cpu->decimal_disabled) {
        adc_decimal(cpu, v);
        return;
    }
    adc_binary(cpu, v);
}

static M6502_INLINE void do_sbc(m6502_t *cpu, uint8_t v) {
    if ((cpu->p & FD) && !cpu->decimal_disabled) {
        sbc_decimal(cpu, v);
        return;
    }
    do_adc(cpu, v ^ 0xFF);
}

static M6502_INLINE void do_cmp(m6502_t *cpu, uint8_t reg, uint8_t v) {
    set_p(cpu, FC | FN | FZ, nz((uint8_t)(reg - v)) | (reg >= v ? FC : 0));
}

/* a register result: N and Z */
static M6502_INLINE uint8_t result(m6502_t *cpu, uint8_t v) {
    set_p(cpu, FN | FZ, nz(v));
    return v;
}

/* Shifts: carry_out is the bit that leaves, C comes from it */
static M6502_INLINE uint8_t shifted(m6502_t *cpu, uint8_t v, uint8_t carry_out) {
    set_p(cpu, FC | FN | FZ, nz(v) | carry_out);
    return v;
}

static M6502_INLINE uint8_t do_asl(m6502_t *cpu, uint8_t v) {
    return shifted(cpu, (uint8_t)(v << 1), v >> 7);
}

static M6502_INLINE uint8_t do_lsr(m6502_t *cpu, uint8_t v) {
    return shifted(cpu, v >> 1, v & 1);
}

static M6502_INLINE uint8_t do_rol(m6502_t *cpu, uint8_t v) {
    return shifted(cpu, (uint8_t)((v << 1) | (cpu->p & FC)), v >> 7);
}

static M6502_INLINE uint8_t do_ror(m6502_t *cpu, uint8_t v) {
    return shifted(cpu, (uint8_t)((v >> 1) | ((cpu->p & FC) << 7)), v & 1);
}

/* ============================================================
 * Instruction fetch
 * ============================================================ */

/* Per opcode: high digit the length, low digit the cycles. Length 6 and 7:
   2 and 3 byte NOPs, their operand is not read. Opcodes not implemented are
   2 cycle NOPs. */
static const uint8_t M6502_TABLE OPCODES[256] = {
    /* 00 */ 0x17, 0x26, 0x12, 0x12, 0x63, 0x23, 0x25, 0x12, 0x13, 0x22, 0x12, 0x12, 0x74, 0x34, 0x36, 0x12,
    /* 10 */ 0x22, 0x25, 0x12, 0x12, 0x63, 0x24, 0x26, 0x12, 0x12, 0x34, 0x12, 0x12, 0x74, 0x34, 0x37, 0x12,
    /* 20 */ 0x36, 0x26, 0x12, 0x12, 0x23, 0x23, 0x25, 0x12, 0x14, 0x22, 0x12, 0x12, 0x34, 0x34, 0x36, 0x12,
    /* 30 */ 0x22, 0x25, 0x12, 0x12, 0x63, 0x24, 0x26, 0x12, 0x12, 0x34, 0x12, 0x12, 0x74, 0x34, 0x37, 0x12,
    /* 40 */ 0x16, 0x26, 0x12, 0x12, 0x63, 0x23, 0x25, 0x12, 0x13, 0x22, 0x12, 0x12, 0x33, 0x34, 0x36, 0x12,
    /* 50 */ 0x22, 0x25, 0x12, 0x12, 0x63, 0x24, 0x26, 0x12, 0x12, 0x34, 0x12, 0x12, 0x74, 0x34, 0x37, 0x12,
    /* 60 */ 0x16, 0x26, 0x12, 0x12, 0x63, 0x23, 0x25, 0x12, 0x14, 0x22, 0x12, 0x12, 0x35, 0x34, 0x36, 0x12,
    /* 70 */ 0x22, 0x25, 0x12, 0x12, 0x63, 0x24, 0x26, 0x12, 0x12, 0x34, 0x12, 0x12, 0x74, 0x34, 0x37, 0x12,
    /* 80 */ 0x63, 0x26, 0x63, 0x12, 0x23, 0x23, 0x23, 0x23, 0x12, 0x63, 0x12, 0x12, 0x34, 0x34, 0x34, 0x34,
    /* 90 */ 0x22, 0x26, 0x12, 0x12, 0x24, 0x24, 0x24, 0x24, 0x12, 0x35, 0x12, 0x12, 0x12, 0x35, 0x12, 0x12,
    /* a0 */ 0x22, 0x26, 0x22, 0x26, 0x23, 0x23, 0x23, 0x23, 0x12, 0x22, 0x12, 0x12, 0x34, 0x34, 0x34, 0x34,
    /* b0 */ 0x22, 0x25, 0x12, 0x25, 0x24, 0x24, 0x24, 0x24, 0x12, 0x34, 0x12, 0x12, 0x34, 0x34, 0x34, 0x34,
    /* c0 */ 0x22, 0x26, 0x63, 0x12, 0x23, 0x23, 0x25, 0x12, 0x12, 0x22, 0x12, 0x12, 0x34, 0x34, 0x36, 0x12,
    /* d0 */ 0x22, 0x25, 0x12, 0x12, 0x63, 0x24, 0x26, 0x12, 0x12, 0x34, 0x12, 0x12, 0x74, 0x34, 0x37, 0x12,
    /* e0 */ 0x22, 0x26, 0x63, 0x12, 0x23, 0x23, 0x25, 0x12, 0x12, 0x22, 0x12, 0x12, 0x34, 0x34, 0x36, 0x12,
    /* f0 */ 0x22, 0x25, 0x12, 0x12, 0x63, 0x24, 0x26, 0x12, 0x12, 0x34, 0x12, 0x12, 0x74, 0x34, 0x37, 0x12,
};

enum { CYCLES_MASK = 0x0f, LENGTH_SHIFT = 4, LENGTH_MASK = 0x03, OPERAND_UNREAD = 0x40 };

/* operand at a served by the machine's hook or split between two pages */
static __attribute__((noinline)) uint16_t operand_slow(m6502_t *cpu, uint16_t a, uint8_t info) {
    const uint8_t length = (info >> LENGTH_SHIFT) & LENGTH_MASK;
    if (length == 1 || (info & OPERAND_UNREAD)) {
        return 0;
    }
    return length == 2 ? m6502_rd(cpu, a) : rd16(cpu, a);
}

/* The operand bytes of the opcode at pc, little endian. In a mapped page both
   are read, an instruction with fewer ignores them. */
static M6502_INLINE uint16_t operand(m6502_t *cpu, uint16_t pc, uint8_t info) {
    const uint8_t *page = cpu->map->read[pc >> MEM_PAGE_SHIFT];
    const uint16_t ofs = pc & MEM_PAGE_MASK;
    if (!page || ofs >= MEM_PAGE_MASK - 1) {
        return operand_slow(cpu, pc + 1, info);
    }

    page += ofs + 1;
#ifdef __ARM_FEATURE_UNALIGNED
    uint16_t v;   // one load, GCC does not merge the byte loads
    memcpy(&v, page, sizeof(v));
    return v;
#else
    // the Xtensa has no unaligned load, GCC would call memcpy
    return (uint16_t)(page[0] | (page[1] << 8));
#endif
}

static M6502_INLINE int branch(m6502_t *cpu, int8_t offset) {
    const uint16_t old = cpu->pc;
    cpu->pc = (uint16_t)(old + offset);
    return 3 + ((old ^ cpu->pc) > 0xFF);
}

enum { VECTOR_NMI = 0xFFFA, VECTOR_RESET = 0xFFFC, VECTOR_IRQ = 0xFFFE, INTERRUPT_CYCLES = 7 };

static __attribute__((noinline)) int interrupt(m6502_t *cpu) {
    const uint16_t vector = cpu->nmi ? VECTOR_NMI : VECTOR_IRQ;
    cpu->nmi = 0;
    push(cpu, cpu->pc >> 8);
    push(cpu, cpu->pc & 0xFF);
    push(cpu, cpu->p & ~FB);
    cpu->p = (cpu->p | FI) & ~FB;
    cpu->pc = rd16(cpu, vector);
    return INTERRUPT_CYCLES;
}

void m6502_reset(m6502_t *cpu) {
    if (!cpu->map) {
        cpu->map = &m6502_no_map;
    }
    cpu->pc = rd16(cpu, VECTOR_RESET);
    cpu->sp = 0xFD;
    cpu->p  = FI | FU;
    cpu->a = cpu->x = cpu->y = 0;
    cpu->irq = cpu->nmi = 0;
}

/* index added to a read address: one cycle more when it leaves the page */
#define INDEXED(base, index) \
    ea = (base); \
    cycles += ((ea & 0xFF) + (index)) >> 8; \
    ea += (index)

/* Cases of the eight addressing modes, from the first opcode of the group.
   Each resolves ea and joins the operation at op, immediates at op_v. */
#define ALU_CASES(first, op) \
    case (first) + 0x00: ea = rd16(cpu, (uint8_t)(v + cpu->x)); goto op; \
    case (first) + 0x04: ea = v; goto op; \
    case (first) + 0x08: goto op##_v; \
    case (first) + 0x0C: goto op; \
    case (first) + 0x10: INDEXED(rd16(cpu, v), cpu->y); goto op; \
    case (first) + 0x14: ea = (uint8_t)(v + cpu->x); goto op; \
    case (first) + 0x18: INDEXED(ea, cpu->y); goto op; \
    case (first) + 0x1C: INDEXED(ea, cpu->x); goto op

/* read-modify-write: memory modes, accumulator apart */
#define RMW_CASES(first, op) \
    case (first) + 0x00: ea = v; goto op; \
    case (first) + 0x08: goto op; \
    case (first) + 0x10: ea = (uint8_t)(v + cpu->x); goto op; \
    case (first) + 0x18: ea += cpu->x; goto op

/* The operation behind the label op: with the operand from ea or in v */
#define READ_OP(op) op: v = m6502_rd(cpu, ea); op##_v:

/* One dispatch per instruction. The cases only resolve the address, each
   operation exists once: a full case per opcode takes 10 KB of RAM. */
int m6502_step(m6502_t *cpu) {
    if (cpu->nmi || (cpu->irq && !(cpu->p & FI))) {
        return interrupt(cpu);
    }

    const uint16_t pc = cpu->pc;
    const uint8_t opcode = m6502_fetch(cpu, pc);
    const uint8_t info = OPCODES[opcode];
    uint32_t cycles = info & CYCLES_MASK;
    uint16_t ea = operand(cpu, pc, info);
    uint8_t v = (uint8_t)ea;
    cpu->pc = pc + ((info >> LENGTH_SHIFT) & LENGTH_MASK);

    switch (opcode) {
    ALU_CASES(0x01, ora);
    ALU_CASES(0x21, and_a);
    ALU_CASES(0x41, eor);
    ALU_CASES(0x61, adc);
    ALU_CASES(0xA1, lda);
    ALU_CASES(0xC1, cmp);
    ALU_CASES(0xE1, sbc);

    READ_OP(ora) cpu->a = result(cpu, cpu->a | v); return cycles;
    READ_OP(and_a) cpu->a = result(cpu, cpu->a & v); return cycles;
    READ_OP(eor) cpu->a = result(cpu, cpu->a ^ v); return cycles;
    READ_OP(adc) do_adc(cpu, v); return cycles;
    READ_OP(sbc) do_sbc(cpu, v); return cycles;
    READ_OP(lda) cpu->a = result(cpu, v); return cycles;
    READ_OP(cmp) do_cmp(cpu, cpu->a, v); return cycles;

    /* LDX LDY */
    case 0xA6: ea = v; goto ldx;
    case 0xB6: ea = (uint8_t)(v + cpu->y); goto ldx;
    case 0xBE: INDEXED(ea, cpu->y); goto ldx;
    case 0xAE:
    ldx: v = m6502_rd(cpu, ea); /* fall through */
    case 0xA2: cpu->x = result(cpu, v); return cycles;

    case 0xA4: ea = v; goto ldy;
    case 0xB4: ea = (uint8_t)(v + cpu->x); goto ldy;
    case 0xBC: INDEXED(ea, cpu->x); goto ldy;
    case 0xAC:
    ldy: v = m6502_rd(cpu, ea); /* fall through */
    case 0xA0: cpu->y = result(cpu, v); return cycles;

    /* LAX (unofficial) */
    case 0xA3: ea = rd16(cpu, (uint8_t)(v + cpu->x)); goto lax;
    case 0xA7: ea = v; goto lax;
    case 0xB7: ea = (uint8_t)(v + cpu->y); goto lax;
    case 0xB3: INDEXED(rd16(cpu, v), cpu->y); goto lax;
    case 0xBF: INDEXED(ea, cpu->y); goto lax;
    case 0xAF:
    lax: cpu->a = cpu->x = result(cpu, m6502_rd(cpu, ea)); return cycles;

    /* CPX CPY BIT */
    case 0xE4: ea = v; /* fall through */
    case 0xEC: v = m6502_rd(cpu, ea); /* fall through */
    case 0xE0: do_cmp(cpu, cpu->x, v); return cycles;
    case 0xC4: ea = v; /* fall through */
    case 0xCC: v = m6502_rd(cpu, ea); /* fall through */
    case 0xC0: do_cmp(cpu, cpu->y, v); return cycles;
    case 0x24: ea = v; /* fall through */
    case 0x2C:
        v = m6502_rd(cpu, ea);
        set_p(cpu, FN | FV | FZ, (v & (FN | FV)) | (cpu->a & v ? 0 : FZ));
        return cycles;

    /* STA STX STY SAX (unofficial) */
    case 0x81: ea = rd16(cpu, (uint8_t)(v + cpu->x)); goto sta;
    case 0x85: ea = v; goto sta;
    case 0x91: ea = rd16(cpu, v) + cpu->y; goto sta;
    case 0x95: ea = (uint8_t)(v + cpu->x); goto sta;
    case 0x99: ea += cpu->y; goto sta;
    case 0x9D: ea += cpu->x; goto sta;
    case 0x8D:
    sta: v = cpu->a; goto store;
    case 0x86: ea = v; goto stx;
    case 0x96: ea = (uint8_t)(v + cpu->y); goto stx;
    case 0x8E:
    stx: v = cpu->x; goto store;
    case 0x84: ea = v; goto sty;
    case 0x94: ea = (uint8_t)(v + cpu->x); goto sty;
    case 0x8C:
    sty: v = cpu->y; goto store;
    case 0x87: ea = v; goto sax;
    case 0x97: ea = (uint8_t)(v + cpu->y); goto sax;
    case 0x8F:
    sax: v = cpu->a & cpu->x; goto store;

    /* shifts, INC, DEC */
    RMW_CASES(0x06, asl);
    RMW_CASES(0x26, rol);
    RMW_CASES(0x46, lsr);
    RMW_CASES(0x66, ror);
    RMW_CASES(0xC6, dec);
    RMW_CASES(0xE6, inc);
    asl: v = do_asl(cpu, m6502_rd(cpu, ea)); goto store;
    rol: v = do_rol(cpu, m6502_rd(cpu, ea)); goto store;
    lsr: v = do_lsr(cpu, m6502_rd(cpu, ea)); goto store;
    ror: v = do_ror(cpu, m6502_rd(cpu, ea)); goto store;
    dec: v = result(cpu, m6502_rd(cpu, ea) - 1); goto store;
    inc: v = result(cpu, m6502_rd(cpu, ea) + 1); goto store;
    case 0x0A: cpu->a = do_asl(cpu, cpu->a); return cycles;
    case 0x2A: cpu->a = do_rol(cpu, cpu->a); return cycles;
    case 0x4A: cpu->a = do_lsr(cpu, cpu->a); return cycles;
    case 0x6A: cpu->a = do_ror(cpu, cpu->a); return cycles;

    store: m6502_wr_inline(cpu, ea, v); return cycles;

    /* branches */
    case 0x10: if (cpu->p & FN) { return cycles; } goto taken;
    case 0x30: if (!(cpu->p & FN)) { return cycles; } goto taken;
    case 0x50: if (cpu->p & FV) { return cycles; } goto taken;
    case 0x70: if (!(cpu->p & FV)) { return cycles; } goto taken;
    case 0x90: if (cpu->p & FC) { return cycles; } goto taken;
    case 0xB0: if (!(cpu->p & FC)) { return cycles; } goto taken;
    case 0xD0: if (cpu->p & FZ) { return cycles; } goto taken;
    case 0xF0: if (!(cpu->p & FZ)) { return cycles; } goto taken;
    taken: return branch(cpu, (int8_t)v);

    /* INX INY DEX DEY, transfers */
    case 0xE8: cpu->x = result(cpu, cpu->x + 1); return cycles;
    case 0xC8: cpu->y = result(cpu, cpu->y + 1); return cycles;
    case 0xCA: cpu->x = result(cpu, cpu->x - 1); return cycles;
    case 0x88: cpu->y = result(cpu, cpu->y - 1); return cycles;
    case 0xAA: cpu->x = result(cpu, cpu->a); return cycles;
    case 0xA8: cpu->y = result(cpu, cpu->a); return cycles;
    case 0x8A: cpu->a = result(cpu, cpu->x); return cycles;
    case 0x98: cpu->a = result(cpu, cpu->y); return cycles;
    case 0xBA: cpu->x = result(cpu, cpu->sp); return cycles;
    case 0x9A: cpu->sp = cpu->x; return cycles;

    /* PHA PHP PLA PLP */
    case 0x48: push(cpu, cpu->a); return cycles;
    case 0x08: push(cpu, cpu->p | FB | FU); return cycles;
    case 0x68: cpu->a = result(cpu, pop(cpu)); return cycles;
    case 0x28: cpu->p = (pop(cpu) | FU) & ~FB; return cycles;

    /* JMP JSR BRK RTI RTS */
    case 0x6C: ea = rd16_bug(cpu, ea); /* fall through */
    case 0x4C: cpu->pc = ea; return cycles;
    case 0x20:
        push(cpu, (uint16_t)(cpu->pc - 1) >> 8);
        push(cpu, (cpu->pc - 1) & 0xFF);
        cpu->pc = ea;
        return cycles;
    case 0x00:
        cpu->pc++;
        push(cpu, cpu->pc >> 8);
        push(cpu, cpu->pc & 0xFF);
        push(cpu, cpu->p | FB | FU);
        cpu->p = (cpu->p | FI) & ~FD;
        cpu->pc = rd16(cpu, VECTOR_IRQ);
        return cycles;
    case 0x40:
        cpu->p = (pop(cpu) | FU) & ~FB;
        ea = pop(cpu);
        cpu->pc = ea | (pop(cpu) << 8);
        return cycles;
    case 0x60:
        ea = pop(cpu);
        cpu->pc = (ea | (pop(cpu) << 8)) + 1;
        return cycles;

    /* flags */
    case 0x18: cpu->p &= ~FC; return cycles;
    case 0x38: cpu->p |= FC; return cycles;
    case 0x58: cpu->p &= ~FI; return cycles;
    case 0x78: cpu->p |= FI; return cycles;
    case 0xB8: cpu->p &= ~FV; return cycles;
    case 0xD8: cpu->p &= ~FD; return cycles;
    case 0xF8: cpu->p |= FD; return cycles;

    /* NOPs; the last opcode spares the range check */
    case 0xFF:
    default: return cycles;
    }
}

void m6502_exec(m6502_t *cpu, int target) {
    int done = 0;
    while (done < target)
        done += m6502_step(cpu);
}
