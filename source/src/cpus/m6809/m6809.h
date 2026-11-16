/*
 * M6809 CPU Emulator for Galagino
 *
 * Lightweight Motorola 6809 emulator designed for ESP32.
 * Supports all standard M6809 instructions including:
 * - 8/16-bit registers: A, B, D(=A:B), X, Y, U, S, PC, DP, CC
 * - Addressing modes: inherent, immediate, direct, indexed, extended
 * - Interrupts: IRQ, FIRQ, NMI
 * - Page 2 (0x10xx) and Page 3 (0x11xx) extended opcodes
 *
 * Interface uses external callbacks for memory access,
 * provided by the machine class (gyruss).
 */

#ifndef M6809_H
#define M6809_H

#include <stdint.h>
#include "../../emulation/mem_pages.h"
#include "../../hal/hal_attr.h"

#ifdef __cplusplus
extern "C" {
#endif

/* Condition Code register bits */
#define M6809_CC_C  0x01  /* Carry */
#define M6809_CC_V  0x02  /* Overflow */
#define M6809_CC_Z  0x04  /* Zero */
#define M6809_CC_N  0x08  /* Negative */
#define M6809_CC_I  0x10  /* IRQ mask */
#define M6809_CC_H  0x20  /* Half carry */
#define M6809_CC_F  0x40  /* FIRQ mask */
#define M6809_CC_E  0x80  /* Entire state saved */

typedef struct m6809_state_S {
    uint8_t  A, B;       /* Accumulators */
    uint16_t X, Y;       /* Index registers */
    uint16_t U, S;       /* User and System stack pointers */
    uint16_t PC;         /* Program counter */
    uint8_t  DP;         /* Direct page register */
    uint8_t  CC;         /* Condition code register */

    int      cycles;     /* Cycles consumed in current step */
    int      total_cycles; /* Total cycles consumed */

    uint8_t  irq_pending;   /* IRQ request pending */
    uint8_t  firq_pending;  /* FIRQ request pending */
    uint8_t  nmi_pending;   /* NMI request pending */
    uint8_t  nmi_armed;     /* NMI armed (requires S to be written first) */

    uint8_t  halted;     /* CPU halted (SYNC/CWAI) */

    /* Optional direct-ROM window for instruction fetches (opcode and
       operand bytes): while PC is inside [rom_base, rom_base+rom_size)
       bytes are read straight from rom_direct[PC-rom_base], skipping the
       m6809_read/m6809_read_opcode callback chain (global trampoline +
       virtual dispatch), which dominates the per-instruction cost.
       Opt-in per machine (used by mappy, dual 6809): m6809_reset() clears
       the window, so it must be (re)installed after every reset call.
       CPUs with KONAMI-1 encrypted opcodes must also set konami1, else
       opcode fetches from the window bypass decryption. */
    const uint8_t *rom_direct;
    uint16_t rom_base;
    uint16_t rom_size;
    uint8_t  konami1;    /* decrypt KONAMI-1 opcodes fetched from rom_direct */

    /* Memory map (MemMap::pages()): a mapped page is read and written
       here without a call, the rest goes to the callbacks. Opcodes come
       from the fetch page, operands from the read page. Set by
       m6809_reset_map(); m6809_reset() leaves nothing mapped. */
    const MemPages *map;
} m6809_state;

/* nothing mapped: every access goes to the callbacks */
extern const MemPages m6809_no_map;

/* Reset the CPU - sets PC from reset vector at 0xFFFE */
void m6809_reset(m6809_state *s);

/* Reset with a memory map: the reset vector is read through it */
void m6809_reset_map(m6809_state *s, const MemPages *map);

/* Execute count instructions, returns the cycles they consumed */
// M6809_NO_IRAM: WiFi builds need the IRAM
#ifdef M6809_NO_IRAM
int m6809_step(m6809_state *s, char count);
#else
HAL_FAST_CODE int m6809_step(m6809_state *s, char count);
#endif

/* Signal an IRQ (active while pending flag set) */
void m6809_irq(m6809_state *s);

/* Signal a FIRQ */
void m6809_firq(m6809_state *s);

/* Signal NMI */
void m6809_nmi(m6809_state *s);

/*
 * External callbacks - must be provided by the machine.
 * These are declared as extern and must be implemented.
 */
extern uint8_t m6809_read(m6809_state *s, uint16_t addr);
extern void m6809_write(m6809_state *s, uint16_t addr, uint8_t val);

/* Separate opcode read for Konami-1 decryption support */
extern uint8_t m6809_read_opcode(m6809_state *s, uint16_t addr);

/* A data byte as the CPU reads it, for a machine that looks at its RAM
   (idle-loop flags): mapped pages are not in its read handler. */
static inline uint8_t m6809_peek(m6809_state *s, uint16_t addr) {
    const uint8_t *page = s->map->read[addr >> MEM_PAGE_SHIFT];
    return page ? page[addr & MEM_PAGE_MASK] : m6809_read(s, addr);
}

#ifdef __cplusplus
}
#endif

#endif /* M6809_H */
