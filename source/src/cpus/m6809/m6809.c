/*
 * M6809 CPU Emulator for Galagino
 * Lightweight implementation targeting Gyruss sub-CPU emulation.
 */

#include "m6809.h"
#include <assert.h>
#include <stdbool.h>
#include <stddef.h>

/* the ESP32 framework builds with -Os */
#pragma GCC optimize ("O2")

/* ============================================================
 * Helper macros
 * ============================================================ */

#define REG_D(s)  ((uint16_t)((s)->A << 8) | (s)->B)
#define SET_D(s,v) do { (s)->A = (uint8_t)((v) >> 8); (s)->B = (uint8_t)(v); } while(0)

/* -Os (framework flags) would leave the per byte fetches as calls */
#define M6809_INLINE inline __attribute__((always_inline))

const MemPages m6809_no_map = {{0}};

/* The step and its helpers, in RAM. The helpers are one copy each: one
   call site per addressing mode and operation keeps the core near 6 KB. */
#ifdef M6809_NO_IRAM
#define M6809_CODE
#define M6809_TABLE
#else
#define M6809_CODE HAL_FAST_CODE
#define M6809_TABLE HAL_FAST_DATA
#endif
#define M6809_HELPER static M6809_CODE __attribute__((noinline))

/* data access: mapped page, else the machine's callback */
static M6809_INLINE uint8_t rd8(m6809_state *s, uint16_t a) {
    const uint8_t *page = s->map->read[a >> MEM_PAGE_SHIFT];
    return page ? page[a & MEM_PAGE_MASK] : m6809_read(s, a);
}

M6809_HELPER void wr8(m6809_state *s, uint16_t a, uint8_t v) {
    uint8_t *page = s->map->write[a >> MEM_PAGE_SHIFT];
    if (page) {
        page[a & MEM_PAGE_MASK] = v;
        return;
    }
    m6809_write(s, a, v);
}

/* high byte first; both bytes from one page lookup unless they are split */
M6809_HELPER uint16_t rd16(m6809_state *s, uint16_t a) {
    const uint8_t *page = s->map->read[a >> MEM_PAGE_SHIFT];
    const uint16_t ofs = a & MEM_PAGE_MASK;
    if (page && ofs != MEM_PAGE_MASK) {
        return (uint16_t)(page[ofs] << 8) | page[ofs + 1];
    }

    const uint8_t hi = rd8(s, a);
    return (uint16_t)(hi << 8) | rd8(s, (uint16_t)(a + 1));
}

static M6809_INLINE void wr16(m6809_state *s, uint16_t a, uint16_t v) {
    wr8(s, a, (uint8_t)(v >> 8));
    wr8(s, (uint16_t)(a + 1), (uint8_t)v);
}

/* operand bytes: data reads at PC */
M6809_HELPER uint8_t fetch8(m6809_state *s) {
    return rd8(s, s->PC++);
}

static M6809_INLINE uint16_t fetch16(m6809_state *s) {
    const uint16_t a = s->PC;
    s->PC += 2;
    return rd16(s, a);
}

/* KONAMI-1 opcode XOR, keyed by address bits A1/A3: index (A3<<1)|A1 */
static const uint8_t HAL_HOT_DATA konami1_xor[4] = { 0x22, 0x82, 0x28, 0x88 };

/* opcodes: the fetch page, else the machine's opcode callback */
static M6809_INLINE uint8_t fetch_op(m6809_state *s) {
    uint16_t pc = s->PC++;
    const uint8_t *page = s->map->fetch[pc >> MEM_PAGE_SHIFT];
    if (!page) {
        return m6809_read_opcode(s, pc);
    }
    uint8_t op = page[pc & MEM_PAGE_MASK];
    if (s->konami1) {
        op ^= konami1_xor[((pc >> 1) & 1) | ((pc >> 2) & 2)];
    }
    return op;
}

static M6809_INLINE void push16(m6809_state *s, uint16_t v) {
    wr8(s, --s->S, (uint8_t)v);
    wr8(s, --s->S, (uint8_t)(v >> 8));
}

enum { CC_NZ = M6809_CC_N | M6809_CC_Z, CC_NZV = CC_NZ | M6809_CC_V, CC_NZVC = CC_NZV | M6809_CC_C };

/* N and Z of a result; flags are computed without branches and CC is
   written once */
static M6809_INLINE uint8_t nz8(uint8_t v) {
    return ((v >> 4) & M6809_CC_N) | (v ? 0 : M6809_CC_Z);
}

static M6809_INLINE uint8_t nz16(uint16_t v) {
    return ((v >> 12) & M6809_CC_N) | (v ? 0 : M6809_CC_Z);
}

static M6809_INLINE void set_cc(m6809_state *s, uint8_t clear, uint8_t set) {
    s->CC = (s->CC & ~clear) | set;
}

/* ============================================================
 * Indexed addressing mode
 * ============================================================ */

/* X, Y, U, S follow each other: postbyte bits 5-6 */
static_assert(offsetof(m6809_state, Y) == offsetof(m6809_state, X) + 2 &&
              offsetof(m6809_state, U) == offsetof(m6809_state, X) + 4 &&
              offsetof(m6809_state, S) == offsetof(m6809_state, X) + 6, "index registers in order");

static M6809_INLINE uint16_t *index_reg(m6809_state *s, uint8_t postbyte) {
    return (uint16_t *)((uint8_t *)s + offsetof(m6809_state, X)) + ((postbyte >> 5) & 3);
}

/* Dummy bus cycles of the indexed modes (MAME m6809.lst INDEXED): reads
   of the following opcode bytes, then of $FFFF (VMA low). Only with
   dummy_reads set: ESB's slapstic switches banks on them. */
static void index_dummies(m6809_state *s, uint8_t pc_reads, uint8_t vma) {
    for (uint8_t i = 0; i < pc_reads; i++) {
        (void)rd8(s, (uint16_t)(s->PC + i));
    }
    for (uint8_t i = 0; i < vma; i++) {
        (void)rd8(s, 0xffff);
    }
}

/* MAME dummy cycles per indexed mode (postbyte bits 0-3): PC reads, VMA */
static const uint8_t INDEX_PC_READS[16] = {1, 1, 1, 1, 1, 1, 1, 0, 1, 0, 0, 2, 0, 0, 0, 0};
static const uint8_t INDEX_VMA[16] = {2, 3, 2, 3, 0, 1, 1, 0, 0, 3, 0, 3, 1, 4, 0, 1};

M6809_HELPER uint16_t indexed_addr(m6809_state *s) {
    uint8_t postbyte = rd8(s, s->PC++);
    uint16_t *reg = index_reg(s, postbyte);
    uint16_t ea;
    int16_t offset;

    if (!(postbyte & 0x80)) {
        /* 5-bit signed offset */
        offset = (int16_t)(int8_t)((postbyte & 0x1F) | ((postbyte & 0x10) ? 0xE0 : 0));
        s->cycles += 1;
        if (s->dummy_reads) {
            index_dummies(s, 1, 1);
        }
        return *reg + offset;
    }

    /* Bit 4 = indirect flag, bits 0-3 = addressing mode */
    uint8_t mode = postbyte & 0x0F;
    uint8_t indirect = postbyte & 0x10;

    /* Special case: mode 0x0F + indirect = [n16] extended indirect */
    if (mode == 0x0F && indirect) {
        ea = fetch16(s); s->cycles += 5;
        if (s->dummy_reads) {
            index_dummies(s, 0, 1);
        }
        ea = rd16(s, ea);
        if (s->dummy_reads) {
            index_dummies(s, 0, 1);
        }
        return ea;
    }

    switch (mode) {
        case 0x00: /* ,R+ */
            ea = *reg; (*reg)++; s->cycles += 2; break;
        case 0x01: /* ,R++ */
            ea = *reg; *reg += 2; s->cycles += 3; break;
        case 0x02: /* ,-R */
            (*reg)--; ea = *reg; s->cycles += 2; break;
        case 0x03: /* ,--R */
            *reg -= 2; ea = *reg; s->cycles += 3; break;
        case 0x04: /* ,R (no offset) */
            ea = *reg; s->cycles += 0; break;
        case 0x05: /* B,R */
            ea = *reg + (int16_t)(int8_t)s->B; s->cycles += 1; break;
        case 0x06: /* A,R */
            ea = *reg + (int16_t)(int8_t)s->A; s->cycles += 1; break;
        case 0x08: /* n8,R */
            offset = (int16_t)(int8_t)fetch8(s);
            ea = *reg + offset; s->cycles += 1; break;
        case 0x09: /* n16,R */
            offset = (int16_t)fetch16(s);
            ea = *reg + offset; s->cycles += 4; break;
        case 0x0B: /* D,R */
            ea = *reg + (int16_t)REG_D(s); s->cycles += 4; break;
        case 0x0C: /* n8,PC */
            offset = (int16_t)(int8_t)fetch8(s);
            ea = s->PC + offset; s->cycles += 1; break;
        case 0x0D: /* n16,PC */
            offset = (int16_t)fetch16(s);
            ea = s->PC + offset; s->cycles += 5; break;
        default:
            ea = 0; break;
    }

    if (s->dummy_reads) {
        index_dummies(s, INDEX_PC_READS[mode], INDEX_VMA[mode]);
    }

    /* Indirect: dereference the computed effective address */
    if (indirect) {
        ea = rd16(s, ea);
        if (s->dummy_reads) {
            index_dummies(s, 0, 1);
        }
        s->cycles += 3;
    }

    return ea;
}

/* ============================================================
 * Operations: the result, its flags in CC
 * ============================================================ */

/* a - b - borrow; also the compares */
M6809_HELPER uint8_t sub8(m6809_state *s, uint8_t a, uint8_t b, uint8_t borrow) {
    const uint32_t r = (uint32_t)a - b - borrow;
    set_cc(s, CC_NZVC, nz8((uint8_t)r) | ((((a ^ b) & (a ^ r)) >> 6) & M6809_CC_V) |
                       ((r >> 8) & M6809_CC_C));
    return (uint8_t)r;
}

M6809_HELPER uint8_t add8(m6809_state *s, uint8_t a, uint8_t b, uint8_t carry) {
    const uint32_t r = (uint32_t)a + b + carry;
    set_cc(s, CC_NZVC | M6809_CC_H,
           nz8((uint8_t)r) | (((a ^ b ^ r) << 1) & M6809_CC_H) |
           (((~(a ^ b) & (a ^ r)) >> 6) & M6809_CC_V) | ((r >> 8) & M6809_CC_C));
    return (uint8_t)r;
}

M6809_HELPER uint16_t sub16(m6809_state *s, uint16_t a, uint16_t b) {
    const uint32_t r = (uint32_t)a - b;
    set_cc(s, CC_NZVC, nz16((uint16_t)r) | ((((a ^ b) & (a ^ r)) >> 14) & M6809_CC_V) |
                       ((r >> 16) & M6809_CC_C));
    return (uint16_t)r;
}

static M6809_INLINE uint16_t add16(m6809_state *s, uint16_t a, uint16_t b) {
    const uint32_t r = (uint32_t)a + b;
    set_cc(s, CC_NZVC, nz16((uint16_t)r) | (((~(a ^ b) & (a ^ r)) >> 14) & M6809_CC_V) |
                       ((r >> 16) & M6809_CC_C));
    return (uint16_t)r;
}

/* load, store, AND, OR, EOR, BIT, TST */
static M6809_INLINE uint8_t logic8(m6809_state *s, uint8_t v) {
    set_cc(s, CC_NZV, nz8(v));
    return v;
}

static M6809_INLINE uint16_t logic16(m6809_state *s, uint16_t v) {
    set_cc(s, CC_NZV, nz16(v));
    return v;
}

/* Taken branches: bit = condition (opcode bits 0-3), entry = CC bits 0-3 (NZVC) */
static const uint16_t M6809_TABLE BRANCH_TAKEN[16] = {
    0x5555, 0x5569, 0xa655, 0xa669, 0x9599, 0x95a9, 0xa699, 0xa6a9,
    0xa955, 0xa969, 0x5a55, 0x5a69, 0xa999, 0xa9a9, 0x9a99, 0x9aa9,
};

static M6809_INLINE bool branch_taken(const m6809_state *s, uint8_t op) {
    return (BRANCH_TAKEN[s->CC & CC_NZVC] >> (op & 0x0f)) & 1;
}

/* Register access by post-byte encoding (TFR/EXG) */
M6809_HELPER uint16_t get_reg(m6809_state *s, uint8_t code) {
    switch (code & 0x0F) {
        case 0x0: return REG_D(s);
        case 0x1: return s->X;
        case 0x2: return s->Y;
        case 0x3: return s->U;
        case 0x4: return s->S;
        case 0x5: return s->PC;
        case 0x8: return s->A;
        case 0x9: return s->B;
        case 0xA: return s->CC;
        case 0xB: return s->DP;
        default:  return 0;
    }
}

M6809_HELPER void set_reg(m6809_state *s, uint8_t code, uint16_t val) {
    switch (code & 0x0F) {
        case 0x0: SET_D(s, val); break;
        case 0x1: s->X = val; break;
        case 0x2: s->Y = val; break;
        case 0x3: s->U = val; break;
        case 0x4: s->S = val; s->nmi_armed = 1; break;
        case 0x5: s->PC = val; break;
        case 0x8: s->A = (uint8_t)val; break;
        case 0x9: s->B = (uint8_t)val; break;
        case 0xA: s->CC = (uint8_t)val; break;
        case 0xB: s->DP = (uint8_t)val; break;
    }
}

/* ============================================================
 * Push/Pull registers: PSHS, PULS, PSHU, PULU, RTI, interrupts
 * ============================================================ */

/* postbyte bits */
enum { REGS_CC = 0x01, REGS_A = 0x02, REGS_B = 0x04, REGS_DP = 0x08,
       REGS_X = 0x10, REGS_Y = 0x20, REGS_US = 0x40, REGS_PC = 0x80, REGS_ALL = 0xff };

/* *sp: S or U, us: the other one. Returns the bytes moved. */
M6809_HELPER uint8_t push_regs(m6809_state *s, uint16_t *sp, uint16_t us, uint8_t regs) {
    const uint16_t top = *sp;
    const uint16_t wide[4] = {s->X, s->Y, us, s->PC};
    for (int8_t i = 3; i >= 0; i--) {
        if (regs & (REGS_X << i)) {
            wr8(s, --*sp, (uint8_t)wide[i]);
            wr8(s, --*sp, (uint8_t)(wide[i] >> 8));
        }
    }

    if (regs & REGS_DP) { wr8(s, --*sp, s->DP); }
    if (regs & REGS_B) { wr8(s, --*sp, s->B); }
    if (regs & REGS_A) { wr8(s, --*sp, s->A); }
    if (regs & REGS_CC) { wr8(s, --*sp, s->CC); }
    return (uint8_t)(top - *sp);
}

/* counterpart, *us: the other stack pointer */
M6809_HELPER uint8_t pull_regs(m6809_state *s, uint16_t *sp, uint16_t *us, uint8_t regs) {
    uint8_t bytes = 0;
    uint8_t *const narrow[4] = {&s->CC, &s->A, &s->B, &s->DP};
    for (uint8_t i = 0; i < 4; i++) {
        if (regs & (REGS_CC << i)) {
            *narrow[i] = rd8(s, (*sp)++);
            bytes++;
        }
    }

    uint16_t *const wide[4] = {&s->X, &s->Y, us, &s->PC};
    for (uint8_t i = 0; i < 4; i++) {
        if (regs & (REGS_X << i)) {
            const uint16_t a = *sp;
            *sp += 2;
            *wide[i] = rd16(s, a);
            bytes += 2;
        }
    }
    return bytes;
}

static void push_entire_state(m6809_state *s) {
    s->CC |= M6809_CC_E;
    push_regs(s, &s->S, s->U, REGS_ALL);
}

/* ============================================================
 * Interrupt handling
 * ============================================================ */

static __attribute__((noinline)) void check_interrupts(m6809_state *s) {
    if (s->nmi_pending && s->nmi_armed) {
        s->nmi_pending = 0;
        /* CWAI (halted==2) already pushed state; skip re-push */
        if (s->halted != 2) push_entire_state(s);
        s->halted = 0;
        s->CC |= M6809_CC_I | M6809_CC_F;
        s->PC = rd16(s, 0xFFFC);
        s->cycles += 19;
        return;
    }

    if (s->firq_pending && !(s->CC & M6809_CC_F)) {
        s->firq_pending = 0;
        if (s->halted != 2) {
            /* Normal FIRQ: push CC and PC only */
            s->CC &= ~M6809_CC_E;
            push16(s, s->PC);
            wr8(s, --s->S, s->CC);
        }
        /* CWAI already pushed entire state (E=1), just vector */
        s->halted = 0;
        s->CC |= M6809_CC_I | M6809_CC_F;
        s->PC = rd16(s, 0xFFF6);
        s->cycles += 10;
        return;
    }

    if (s->irq_pending && !(s->CC & M6809_CC_I)) {
        s->irq_pending = 0;
        /* CWAI (halted==2) already pushed state; skip re-push */
        if (s->halted != 2) push_entire_state(s);
        s->halted = 0;
        s->CC |= M6809_CC_I;
        s->PC = rd16(s, 0xFFF8);
        s->cycles += 19;
        return;
    }

    /* SYNC (halted==1): if interrupt arrived but is masked, just resume */
    if (s->halted == 1 && (s->irq_pending || s->firq_pending || s->nmi_pending)) {
        s->halted = 0;
    }
}

/* ============================================================
 * Reset
 * ============================================================ */

void m6809_reset(m6809_state *s) {
    m6809_reset_map(s, &m6809_no_map);
}

void m6809_reset_map(m6809_state *s, const MemPages *map) {
    s->map = map;
    s->A = s->B = 0;
    s->X = s->Y = s->U = s->S = 0;
    s->DP = 0;
    s->CC = M6809_CC_I | M6809_CC_F;
    s->irq_pending = s->firq_pending = s->nmi_pending = 0;
    s->nmi_armed = 0;
    s->halted = 0;
    s->cycles = 0;
    s->total_cycles = 0;
    s->konami1 = 0;
    s->PC = rd16(s, 0xFFFE);
}

/* In RAM: machines call it before every step while the line is held, mostly
   masked by the handler that runs */
void M6809_CODE m6809_irq(m6809_state *s) {
    s->irq_pending = 1;
    if ((s->CC & M6809_CC_I) && !(s->halted | s->nmi_pending | s->firq_pending)) {
        return;
    }
    check_interrupts(s);

    if (s->halted) {
      s->cycles = 1;
      s->total_cycles += 1;
      return; 
    }
}

void m6809_firq(m6809_state *s) {
    s->firq_pending = 1;
}

/* m6809_step() does not poll: vector now, or stay pending until armed */
void m6809_nmi(m6809_state *s) {
    s->nmi_pending = 1;
    check_interrupts(s);
}

/* ============================================================
 * Main execute step
 * ============================================================
 *
 * Opcodes 80-ff (and their 10xx / 11xx variants) and the read-modify-write
 * columns 0x, 4x-7x are regular: bits 4-5 (4-6) select the operand, bits
 * 0-3 the operation. The operand is resolved once, then one switch runs
 * the operation.
 */

enum { CYCLES_NOP = 2, OP_BSR = 0x8d };

/* operations in opcode bits 0-3; RMW_ in 0x, 4x-7x, ALU_ in 80-ff */
enum { RMW_NEG = 0x0, RMW_COM = 0x3, RMW_LSR = 0x4, RMW_ROR = 0x6, RMW_ASR = 0x7, RMW_ASL = 0x8,
       RMW_ROL = 0x9, RMW_DEC = 0xa, RMW_INC = 0xc, RMW_TST = 0xd, RMW_JMP = 0xe, RMW_CLR = 0xf };
enum { ALU_SUB = 0x0, ALU_CMP = 0x1, ALU_SBC = 0x2, ALU_SUBD = 0x3, ALU_AND = 0x4, ALU_BIT = 0x5,
       ALU_LD = 0x6, ALU_ST = 0x7, ALU_EOR = 0x8, ALU_ADC = 0x9, ALU_OR = 0xa, ALU_ADD = 0xb,
       ALU_CMPX = 0xc, ALU_JSR = 0xd, ALU_LDX = 0xe, ALU_STX = 0xf };
enum { OPERAND_IMM, OPERAND_DIRECT, OPERAND_INDEXED, OPERAND_EXTENDED };

/* cycles of 0x and 4x-ff, without those of the indexed mode; 0: undefined
   or not in these columns */
static const uint8_t M6809_TABLE M6809_CYCLES[256] = {
/*        0  1  2  3  4  5  6  7  8  9  a  b  c  d  e  f */
/* 0x */  6, 0, 0, 6, 6, 0, 6, 6, 6, 6, 6, 0, 6, 6, 3, 6,
/* 1x */  0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0,
/* 2x */  0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0,
/* 3x */  0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0,
/* 4x */  2, 0, 0, 2, 2, 0, 2, 2, 2, 2, 2, 0, 2, 2, 0, 2,
/* 5x */  2, 0, 0, 2, 2, 0, 2, 2, 2, 2, 2, 0, 2, 2, 0, 2,
/* 6x */  6, 0, 0, 6, 6, 0, 6, 6, 6, 6, 6, 0, 6, 6, 3, 6,
/* 7x */  7, 0, 0, 7, 7, 0, 7, 7, 7, 7, 7, 0, 7, 7, 4, 7,
/* 8x */  2, 2, 2, 4, 2, 2, 2, 0, 2, 2, 2, 2, 4, 7, 3, 0,
/* 9x */  4, 4, 4, 6, 4, 4, 4, 4, 4, 4, 4, 4, 6, 7, 5, 5,
/* ax */  4, 4, 4, 6, 4, 4, 4, 4, 4, 4, 4, 4, 6, 7, 5, 5,
/* bx */  5, 5, 5, 7, 5, 5, 5, 5, 5, 5, 5, 5, 7, 8, 6, 6,
/* cx */  2, 2, 2, 4, 2, 2, 2, 0, 2, 2, 2, 2, 3, 0, 3, 0,
/* dx */  4, 4, 4, 6, 4, 4, 4, 4, 4, 4, 4, 4, 5, 5, 5, 5,
/* ex */  4, 4, 4, 6, 4, 4, 4, 4, 4, 4, 4, 4, 5, 5, 5, 5,
/* fx */  5, 5, 5, 7, 5, 5, 5, 5, 5, 5, 5, 5, 6, 6, 6, 6,
};

static M6809_INLINE uint16_t direct_addr(m6809_state *s) {
    return (uint16_t)(s->DP << 8) | rd8(s, s->PC++);
}

/* result of the read-modify-write operation fn on v, flags set */
static M6809_INLINE uint8_t rmw_result(m6809_state *s, uint8_t fn, uint8_t v) {
    const uint8_t carry = s->CC & M6809_CC_C;
    uint8_t r;
    switch (fn) {
        case RMW_NEG:
            return sub8(s, 0, v, 0);
        case RMW_COM:
            r = ~v;
            set_cc(s, CC_NZVC, nz8(r) | M6809_CC_C);
            return r;
        case RMW_LSR:
            r = v >> 1;
            set_cc(s, CC_NZ | M6809_CC_C, nz8(r) | (v & 1));
            return r;
        case RMW_ROR:
            r = (v >> 1) | (carry << 7);
            set_cc(s, CC_NZ | M6809_CC_C, nz8(r) | (v & 1));
            return r;
        case RMW_ASR:
            r = (v >> 1) | (v & 0x80);
            set_cc(s, CC_NZ | M6809_CC_C, nz8(r) | (v & 1));
            return r;
        case RMW_ASL:
        case RMW_ROL:
            r = (v << 1) | (fn == RMW_ROL ? carry : 0);
            set_cc(s, CC_NZVC, nz8(r) | (((v ^ r) >> 6) & M6809_CC_V) | (v >> 7));
            return r;
        case RMW_DEC:
            r = v - 1;
            set_cc(s, CC_NZV, nz8(r) | (v == 0x80 ? M6809_CC_V : 0));
            return r;
        case RMW_INC:
            r = v + 1;
            set_cc(s, CC_NZV, nz8(r) | (v == 0x7f ? M6809_CC_V : 0));
            return r;
        case RMW_CLR:
            set_cc(s, CC_NZVC, M6809_CC_Z);
            return 0;
        default: /* RMW_TST */
            return logic8(s, v);
    }
}

/* columns 0x (direct), 4x (A), 5x (B), 6x (indexed), 7x (extended) */
static M6809_INLINE void rmw(m6809_state *s, uint8_t op) {
    const uint8_t fn = op & 0x0f;
    uint16_t ea;
    switch (op >> 4) {
        case 0x4: s->A = rmw_result(s, fn, s->A); return;
        case 0x5: s->B = rmw_result(s, fn, s->B); return;
        case 0x0: ea = direct_addr(s); break;
        case 0x6: ea = indexed_addr(s); break;
        default: ea = fetch16(s); break;
    }

    if (fn == RMW_JMP) {
        s->PC = ea;
        return;
    }
    const uint8_t r = rmw_result(s, fn, fn == RMW_CLR ? 0 : rd8(s, ea));
    if (fn != RMW_TST) {
        wr8(s, ea, r);
    }
}

/* address of the operand of 80-ff */
static M6809_INLINE uint16_t operand_addr(m6809_state *s, uint8_t op) {
    enum { WIDE = 1 << ALU_SUBD | 1 << ALU_CMPX | 1 << ALU_LDX }; /* 16 bit immediate */
    switch ((op >> 4) & 3) {
        case OPERAND_IMM: {
            const uint16_t ea = s->PC;
            s->PC = ea + 1 + ((WIDE >> (op & 0x0f)) & 1);
            return ea;
        }
        case OPERAND_DIRECT: return direct_addr(s);
        case OPERAND_INDEXED: return indexed_addr(s);
        default: return fetch16(s);
    }
}

static_assert(offsetof(m6809_state, B) == offsetof(m6809_state, A) + 1, "A, B in order");

/* 80-ff: bit 6 selects B, D, U instead of A, X */
static M6809_INLINE void alu(m6809_state *s, uint8_t op) {
    uint16_t ea = operand_addr(s, op);
    const uint8_t high = (op >> 6) & 1;
    uint8_t *const acc = &s->A + high; /* B follows A */

    switch (op & 0x0f) {
        case ALU_SUB: *acc = sub8(s, *acc, rd8(s, ea), 0); return;
        case ALU_CMP: sub8(s, *acc, rd8(s, ea), 0); return;
        case ALU_SBC: *acc = sub8(s, *acc, rd8(s, ea), s->CC & M6809_CC_C); return;
        case ALU_AND: *acc = logic8(s, *acc & rd8(s, ea)); return;
        case ALU_BIT: logic8(s, *acc & rd8(s, ea)); return;
        case ALU_LD:  *acc = logic8(s, rd8(s, ea)); return;
        case ALU_EOR: *acc = logic8(s, *acc ^ rd8(s, ea)); return;
        case ALU_ADC: *acc = add8(s, *acc, rd8(s, ea), s->CC & M6809_CC_C); return;
        case ALU_OR:  *acc = logic8(s, *acc | rd8(s, ea)); return;
        case ALU_ADD: *acc = add8(s, *acc, rd8(s, ea), 0); return;

        case ALU_ST: {
            const uint8_t v = *acc;
            wr8(s, ea, v);
            logic8(s, v);
            return;
        }

        case ALU_SUBD: { /* SUBD, ADDD */
            const uint16_t m = rd16(s, ea), d = REG_D(s);
            const uint16_t r = high ? add16(s, d, m) : sub16(s, d, m);
            SET_D(s, r);
            return;
        }

        case ALU_CMPX: { /* CMPX, LDD */
            const uint16_t m = rd16(s, ea);
            if (high) {
                SET_D(s, m);
                logic16(s, m);
                return;
            }
            sub16(s, s->X, m);
            return;
        }

        case ALU_JSR: /* BSR, JSR, STD */
            if (high) {
                const uint16_t d = REG_D(s);
                wr16(s, ea, d);
                logic16(s, d);
                return;
            }
            if (op == OP_BSR) {
                ea = s->PC + (int8_t)rd8(s, ea);
            }
            push16(s, s->PC);
            s->PC = ea;
            return;

        case ALU_LDX: /* LDX, LDU */
            *(high ? &s->U : &s->X) = logic16(s, rd16(s, ea));
            return;

        case ALU_STX: { /* STX, STU */
            const uint16_t v = high ? s->U : s->X;
            wr16(s, ea, v);
            logic16(s, v);
            return;
        }
    }
}

/* 1x and 3x without 10, 11: transfers, stacks, LEA, returns; undefined
   opcodes of every column */
static M6809_INLINE void control(m6809_state *s, uint8_t op) {
    uint8_t postbyte;
    uint16_t val16;
    switch (op) {
        case 0x13: /* SYNC - halt until any interrupt (halted=1) */
            s->halted = 1;
            s->cycles = 4; break;

        case 0x16: /* LBRA */
            val16 = fetch16(s);
            s->PC += val16;
            s->cycles = 5; break;

        case 0x17: /* LBSR */
            val16 = fetch16(s);
            push16(s, s->PC);
            s->PC += val16;
            s->cycles = 9; break;

        case 0x19: /* DAA */
        {
            uint16_t t = s->A;
            uint8_t cf = 0;
            uint8_t msn = s->A & 0xF0;
            uint8_t lsn = s->A & 0x0F;
            if (lsn > 9 || (s->CC & M6809_CC_H)) { cf |= 0x06; }
            if (msn > 0x80 && lsn > 9) { cf |= 0x60; }
            if (msn > 0x90 || (s->CC & M6809_CC_C)) { cf |= 0x60; }
            t += cf;
            s->A = (uint8_t)t;
            set_cc(s, CC_NZV, nz8(s->A) | ((t >> 8) & M6809_CC_C));
            s->cycles = 2;
            break;
        }

        case 0x1A: /* ORCC #imm */
            postbyte = fetch8(s);
            s->CC |= postbyte;
            s->cycles = 3; break;

        case 0x1C: /* ANDCC #imm */
            postbyte = fetch8(s);
            s->CC &= postbyte;
            s->cycles = 3; break;

        case 0x1D: /* SEX */
            s->A = (s->B & 0x80) ? 0xFF : 0x00;
            set_cc(s, CC_NZ, nz16(REG_D(s)));
            s->cycles = 2; break;

        case 0x1E: /* EXG r,r */
        {
            postbyte = fetch8(s);
            const uint16_t first = get_reg(s, postbyte >> 4), second = get_reg(s, postbyte);
            set_reg(s, postbyte >> 4, second);
            set_reg(s, postbyte, first);
            s->cycles = 8; break;
        }

        case 0x1F: /* TFR r,r */
            postbyte = fetch8(s);
            set_reg(s, postbyte, get_reg(s, postbyte >> 4));
            s->cycles = 6; break;

        case 0x30: /* LEAX */
        case 0x31: /* LEAY */
            val16 = indexed_addr(s);
            *(op == 0x30 ? &s->X : &s->Y) = val16;
            set_cc(s, M6809_CC_Z, val16 ? 0 : M6809_CC_Z);
            s->cycles += 4; break;

        case 0x32: /* LEAS */
            val16 = indexed_addr(s);
            s->S = val16;
            s->nmi_armed = 1;
            s->cycles += 4; break;

        case 0x33: /* LEAU */
            val16 = indexed_addr(s);
            s->U = val16;
            s->cycles += 4; break;

        case 0x34: /* PSHS */
            postbyte = fetch8(s);
            s->cycles = 5 + push_regs(s, &s->S, s->U, postbyte); break;

        case 0x35: /* PULS */
            postbyte = fetch8(s);
            s->cycles = 5 + pull_regs(s, &s->S, &s->U, postbyte); break;

        case 0x36: /* PSHU */
            postbyte = fetch8(s);
            s->cycles = 5 + push_regs(s, &s->U, s->S, postbyte); break;

        case 0x37: /* PULU */
            postbyte = fetch8(s);
            s->cycles = 5 + pull_regs(s, &s->U, &s->S, postbyte);
            if (postbyte & REGS_US) {
                s->nmi_armed = 1;
            }
            break;

        case 0x39: /* RTS */
            val16 = s->S;
            s->S += 2;
            s->PC = rd16(s, val16);
            s->cycles = 5; break;

        case 0x3A: /* ABX */
            s->X += s->B;
            s->cycles = 3; break;

        case 0x3B: /* RTI */
            pull_regs(s, &s->S, &s->U, REGS_CC);
            s->cycles = 4 + pull_regs(s, &s->S, &s->U, s->CC & M6809_CC_E ? REGS_ALL & ~REGS_CC : REGS_PC);
            break;

        case 0x3C: /* CWAI - pre-push state, then halt (halted=2) */
            postbyte = fetch8(s);
            s->CC &= postbyte;
            push_entire_state(s);
            s->halted = 2;
            s->cycles = 20; break;

        case 0x3D: /* MUL */
            val16 = (uint16_t)s->A * (uint16_t)s->B;
            SET_D(s, val16);
            set_cc(s, M6809_CC_Z | M6809_CC_C, (val16 ? 0 : M6809_CC_Z) | (s->B >> 7));
            s->cycles = 11; break;

        case 0x3F: /* SWI */
            push_entire_state(s);
            s->CC |= M6809_CC_I | M6809_CC_F;
            s->PC = rd16(s, 0xFFFA);
            s->cycles = 19; break;

        default: /* NOP, undefined */
            s->cycles = CYCLES_NOP;
            break;
    }
}

/* page 2 (10xx, page 1 here) and page 3 (11xx, 2) */
M6809_HELPER void prefixed(m6809_state *s, uint8_t page) {
    const uint8_t op = fetch_op(s);
    if (page == 1 && (op & 0xf0) == 0x20) { /* long branches */
        const uint16_t offset = fetch16(s);
        if (branch_taken(s, op)) {
            s->PC += offset;
        }
        s->cycles = 5;
        return;
    }
    if (op == 0x3f) { /* SWI2, SWI3 */
        push_entire_state(s);
        s->PC = rd16(s, page == 1 ? 0xFFF4 : 0xFFF2);
        s->cycles = 20;
        return;
    }

    /* the 16 bit operations: other registers, one cycle longer */
    const uint8_t fn = op & 0x0f;
    const bool high = op & 0x40;
    const bool load = fn == ALU_LDX, store = fn == ALU_STX;
    const bool compare = !high && (fn == ALU_SUBD || fn == ALU_CMPX);
    if (op < 0x80 || !M6809_CYCLES[op] || !(compare || (page == 1 && (load || store)))) {
        s->cycles = CYCLES_NOP;
        return;
    }

    const uint16_t ea = operand_addr(s, op);
    uint16_t *const reg = high ? &s->S : &s->Y;
    if (compare) { /* CMPD, CMPY; CMPU, CMPS */
        const uint16_t m = rd16(s, ea);
        const uint16_t v = fn == ALU_CMPX ? (page == 1 ? s->Y : s->S) : (page == 1 ? REG_D(s) : s->U);
        sub16(s, v, m);
    } else if (load) { /* LDY, LDS */
        *reg = logic16(s, rd16(s, ea));
        if (high) {
            s->nmi_armed = 1;
        }
    } else { /* STY, STS */
        wr16(s, ea, *reg);
        logic16(s, *reg);
    }
    s->cycles += M6809_CYCLES[op] + 1;
}

/* One instruction, returns its cycles. On Cortex-M apart from the loop
   below: it saves fewer registers, a third of the time of a short
   instruction. The Xtensa's register windows save none, only the second
   call costs time there. */
#ifdef __XTENSA__
#define STEP_ONE static M6809_INLINE
#define STEP_ONE_DIRECT 0
#else
#define STEP_ONE M6809_HELPER
#define STEP_ONE_DIRECT 1
#endif

STEP_ONE int step_one(m6809_state *s) {
    /* cycles of this instruction only: indexed modes add to it */
    s->cycles = 0;

    /* CWAI (halted==2): CPU is stopped with its state already pushed, waiting
       for an interrupt, do not fetch. check_interrupts() clears halted and
       vectors when the IRQ arrives. Executing past CWAI re-pushes 12 bytes per
       loop pass and makes the eventual RTI pop a misaligned frame (wild PC).
       SYNC (halted==1) keeps falling through as before. */
    if (s->halted == 2) {
        s->total_cycles += 1;
        return 1;
    }

    const uint8_t op = fetch_op(s);
    int cycles = M6809_CYCLES[op];
    if (cycles) {
        if (op & 0x80) {
            alu(s, op);
        } else {
            rmw(s, op);
        }
        cycles += s->cycles;
    } else if ((op >> 4) == 0x2) { /* short branches */
        const uint16_t offset = (int8_t)rd8(s, s->PC++);
        if (branch_taken(s, op)) {
            s->PC += offset;
        }
        cycles = 3;
    } else {
        if ((op & 0xfe) == 0x10) {
            prefixed(s, 1 + (op & 1));
        } else {
            control(s, op);
        }
        cycles = s->cycles;
    }

    s->cycles = cycles;
    s->total_cycles += cycles;
    return cycles;
}

int m6809_step(m6809_state *s, char count) {
    if (STEP_ONE_DIRECT && count == 1) {
        return step_one(s);
    }

    int sum = 0;
    for (int i = 0; i < count; i++) {
        sum += step_one(s);
    }
    return sum;
}
