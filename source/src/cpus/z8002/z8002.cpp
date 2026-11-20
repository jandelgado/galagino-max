// Z8002 shell around MAME's opcode handlers. Bus access, run loop and
// interrupt entry follow MAME's z8000.cpp (BSD-3-Clause, Juergen Buchmueller,
// Ernesto Corvi; see LICENSE-MAME) for the Z8002 only, without the device
// framework. Byte access: the page holds native-endian words, so on a
// little-endian host the even (high) byte of a word sits at offset ^ 1.

#include "z8002.h"

#include <string.h>

#include "z8000cpu.h"

// z8000cpu.h needs these from MAME's endianness.h; little-endian hosts only
#define BYTE_XOR_BE(a) ((a) ^ 1)
#define BYTE4_XOR_BE(a) ((a) ^ 3)
#define BYTE8_XOR_BE(a) ((a) ^ 7)

// MAME logging, compiled out
#define LOG(...) \
  do {           \
  } while (0)

typedef Z8002 z8002_device;

// handlers name MAME's address space type for local space references
enum { ENDIANNESS_BIG };
template <int ADDR_WIDTH, int DATA_WIDTH, int ADDR_SHIFT, int ENDIAN>
struct memory_access {
  typedef Z8002Space specific;
};

Z8002::Space Z8002::m_program, Z8002::m_data, Z8002::m_stack;

// zero, sign and parity flags of a byte result (MAME builds it in init_tables)
static constexpr int parity(int v) { return v == 0 ? 0 : ((v & 1) ^ parity(v >> 1)); }
static constexpr uint8_t zsp(int v) {
  return (v == 0 ? F_Z : 0) | ((v & 128) ? F_S : 0) | (parity(v) ? 0 : F_PV);
}
#define ZSP4(n) zsp(n), zsp((n) + 1), zsp((n) + 2), zsp((n) + 3)
#define ZSP16(n) ZSP4(n), ZSP4((n) + 4), ZSP4((n) + 8), ZSP4((n) + 12)
#define ZSP64(n) ZSP16(n), ZSP16((n) + 16), ZSP16((n) + 32), ZSP16((n) + 48)
const uint8_t Z8002::z8000_zsp[256] = {ZSP64(0), ZSP64(64), ZSP64(128), ZSP64(192)};

Z8002::Z8002() {
  memset(m_op, 0, sizeof(m_op));
  m_ppc = m_pc = 0;
  m_pc_b15 = m_addr_b15 = 0;
  m_psapseg = m_psapoff = 0;
  m_fcw = m_refresh = 0;
  m_nspseg = m_nspoff = 0;
  m_irq_req = 0;
  m_irq_vec = 0;
  m_op_valid = 0;
  memset(&m_regs, 0, sizeof(m_regs));
  memset(m_irq_state, 0, sizeof(m_irq_state));
  m_halt = false;
  m_icount = 0;
  memset(&m_bus, 0, sizeof(m_bus));
  m_tables = nullptr;
  m_invalid_ops = 0;
}

// Fills one 256-opcode chunk as MAME's init_tables does: later rows win.
void Z8002::fillChunk(uint16_t *rows, uint32_t first) {
  const uint32_t last = first + 0xff;
  memset(rows, 0, 256 * sizeof(rows[0]));
  for (const Z8000_init *r = table; r->size; r++) {
    if ((uint32_t)r->end < first || (uint32_t)r->beg > last) {
      continue;
    }
    // first opcode of the row's step sequence inside the chunk
    uint32_t op = (uint32_t)r->beg;
    if (op < first) {
      op += (first - op + r->step - 1) / r->step * r->step;
    }
    for (; op <= (uint32_t)r->end && op <= last; op += r->step) {
      rows[op - first] = (uint16_t)(r - table);
    }
  }
}

const Z8002::Tables *Z8002::buildTables(void *mem) {
  Tables *t = (Tables *)mem;
  int unique = 0;
  uint16_t chunk[256];

  for (uint32_t first = 0; first < 0x10000; first += 256) {
    fillChunk(chunk, first);

    // deduplicate the chunk's 16 blocks against the ones seen so far
    for (int b = 0; b < 256 / BLOCK_SIZE; b++) {
      const uint16_t *rows = chunk + b * BLOCK_SIZE;
      int found = unique - 1;
      while (found >= 0 && memcmp(t->rows[found], rows, sizeof(t->rows[0])) != 0) {
        found--;
      }
      if (found < 0) {
        if (unique == UNIQUE_BLOCKS) {
          return nullptr;  // table changed upstream: update UNIQUE_BLOCKS
        }
        memcpy(t->rows[unique], rows, sizeof(t->rows[0]));
        found = unique++;
      }
      t->block[(first >> BLOCK_SHIFT) + b] = (uint16_t)found;
    }
  }
  return unique == UNIQUE_BLOCKS ? t : nullptr;
}

void Z8002::attach(const Bus &bus, const Tables *tables) {
  m_bus = bus;
  m_tables = tables;
}

uint16_t Z8002::readWord(uint16_t addr) const {
  return m_bus.rpage[addr >> PAGE_SHIFT][(addr & 0xff) >> 1];
}

// data reads: an unmapped page is a device with read side effects
uint16_t Z8002::readData(uint16_t addr) const {
  const uint16_t *page = m_bus.rpage[addr >> PAGE_SHIFT];
  if (!page) {
    return m_bus.readIo(m_bus.ctx, addr);
  }
  return page[(addr & 0xff) >> 1];
}

uint8_t Z8002::readByte(uint16_t addr) const {
  const uint16_t *page = m_bus.rpage[addr >> PAGE_SHIFT];
  if (!page) {
    const uint16_t value = m_bus.readIo(m_bus.ctx, (uint16_t)(addr & ~1));
    return (addr & 1) ? (uint8_t)value : (uint8_t)(value >> 8);
  }
  return ((const uint8_t *)page)[(addr & 0xff) ^ 1];
}

void Z8002::writeWord(uint16_t addr, uint16_t value, uint16_t mask) {
  uint16_t *page = m_bus.wpage[addr >> PAGE_SHIFT];
  if (!page) {
    m_bus.writeIo(m_bus.ctx, addr, value, mask);
    return;
  }

  uint16_t &cell = page[(addr & 0xff) >> 1];
  cell = (uint16_t)((cell & ~mask) | (value & mask));
}

uint32_t Z8002::addr_add(uint32_t addr, uint32_t addend) {
  return (addr & 0xffff0000) | ((addr + addend) & 0xffff);
}

uint32_t Z8002::addr_sub(uint32_t addr, uint32_t subtrahend) {
  return (addr & 0xffff0000) | ((addr - subtrahend) & 0xffff);
}

uint16_t Z8002::RDOP() {
  uint16_t res = readWord((uint16_t)m_pc);
  m_pc += 2;
  return res;
}

uint32_t Z8002::get_operand(int opnum) {
  if (!(m_op_valid & (1 << opnum))) {
    m_op[opnum] = readWord((uint16_t)m_pc);
    m_pc += 2;
    m_op_valid |= (1 << opnum);
  }
  return m_op[opnum];
}

uint32_t Z8002::get_addr_operand(int opnum) { return get_operand(opnum); }

uint32_t Z8002::get_raw_addr_operand(int opnum) { return get_operand(opnum); }

uint8_t Z8002::RDMEM_B(Space, uint32_t addr) { return readByte((uint16_t)addr); }

uint16_t Z8002::RDMEM_W(Space, uint32_t addr) { return readData((uint16_t)(addr & ~1)); }

uint32_t Z8002::RDMEM_L(Space, uint32_t addr) {
  addr &= ~1;
  const uint32_t result = (uint32_t)readData((uint16_t)addr) << 16;
  return result + readData((uint16_t)addr_add(addr, 2));
}

void Z8002::WRMEM_B(Space, uint32_t addr, uint8_t value) {
  uint16_t *page = m_bus.wpage[(addr & 0xffff) >> PAGE_SHIFT];
  if (page) {
    ((uint8_t *)page)[(addr & 0xff) ^ 1] = value;
    return;
  }
  const uint16_t value16 = (uint16_t)(value | (value << 8));
  m_bus.writeIo(m_bus.ctx, (uint16_t)(addr & ~1), value16, (addr & 1) ? 0x00ff : 0xff00);
}

void Z8002::WRMEM_W(Space, uint32_t addr, uint16_t value) {
  writeWord((uint16_t)(addr & ~1), value, 0xffff);
}

void Z8002::WRMEM_L(Space, uint32_t addr, uint32_t value) {
  addr &= ~1;
  writeWord((uint16_t)addr, (uint16_t)(value >> 16), 0xffff);
  writeWord((uint16_t)addr_add(addr, 2), (uint16_t)value, 0xffff);
}

// no I/O devices: unmapped reads give 0 as in MAME
uint8_t Z8002::RDPORT_B(int, uint16_t) { return 0; }
uint16_t Z8002::RDPORT_W(int, uint16_t) { return 0; }
void Z8002::WRPORT_B(int, uint16_t, uint8_t) {}
void Z8002::WRPORT_W(int, uint16_t, uint16_t) {}

void Z8002::cycles(int cycles) { m_icount -= cycles; }

#include "z8000ops.hxx"
#include "z8000tbl.hxx"

void Z8002::PUSH_PC() { PUSHW(SP, m_pc); }

uint32_t Z8002::GET_PC(uint32_t VEC) { return RDMEM_W(m_data, VEC + 2); }

uint16_t Z8002::GET_FCW(uint32_t VEC) { return RDMEM_W(m_data, VEC); }

uint32_t Z8002::F_SEG_Z8001() { return 0; }

uint32_t Z8002::PSA_ADDR() { return m_psapoff; }

uint32_t Z8002::read_irq_vector() { return RDMEM_W(m_data, VEC00 + 2 * (m_irq_vec & 0xff)); }

// MAME z8002_device::Interrupt, without the acknowledge callbacks
void Z8002::Interrupt() {
  const uint16_t fcw = m_fcw;

  if (m_irq_req & Z8000_RESET) {
    m_pc = RDMEM_W(m_program, 4);
    m_irq_req &= Z8000_NVI | Z8000_VI;
    CHANGE_FCW(RDMEM_W(m_program, 2));
    return;
  }

  // traps push the first word of the instruction, interrupts the vector tag
  uint32_t vec;
  uint8_t bit;
  uint16_t tag;
  if (m_irq_req & Z8000_EPU) {
    vec = EPU, bit = Z8000_EPU, tag = (uint16_t)m_op[0];
  } else if (m_irq_req & Z8000_TRAP) {
    vec = TRAP, bit = Z8000_TRAP, tag = (uint16_t)m_op[0];
  } else if (m_irq_req & Z8000_SYSCALL) {
    vec = SYSCALL, bit = Z8000_SYSCALL, tag = (uint16_t)m_op[0];
  } else if (m_irq_req & Z8000_NMI) {
    m_irq_vec = IACK_DEFAULT;
    m_halt = false;
    vec = NMI, bit = Z8000_NMI, tag = m_irq_vec;
  } else if (m_irq_req & Z8000_SEGTRAP) {
    m_irq_vec = IACK_DEFAULT;
    vec = SEGTRAP, bit = Z8000_SEGTRAP, tag = m_irq_vec;
  } else if ((m_irq_req & Z8000_VI) && (m_fcw & F_VIE)) {
    m_irq_vec = IACK_DEFAULT;
    m_halt = false;
    CHANGE_FCW(fcw | F_S_N);
    PUSH_PC();
    PUSHW(SP, fcw);
    PUSHW(SP, m_irq_vec);
    m_pc = read_irq_vector();
    m_irq_req &= ~Z8000_VI;
    CHANGE_FCW(GET_FCW(VI));
    return;
  } else if ((m_irq_req & Z8000_NVI) && (m_fcw & F_NVIE)) {
    m_irq_vec = IACK_DEFAULT;
    m_halt = false;
    vec = NVI, bit = Z8000_NVI, tag = m_irq_vec;
  } else {
    return;
  }

  CHANGE_FCW(fcw | F_S_N);
  PUSH_PC();
  PUSHW(SP, fcw);
  PUSHW(SP, tag);
  m_pc = GET_PC(vec);
  m_irq_req &= ~bit;
  CHANGE_FCW(GET_FCW(vec));
}

void Z8002::reset() {
  m_irq_req |= Z8000_RESET;
  m_refresh &= 0x7fff;
  m_halt = false;
}

// MAME execute_set_input(NVI_LINE): the request waits for F_NVIE
void Z8002::setNvi(bool asserted) {
  m_irq_state[NVI_LINE] = asserted ? ASSERT_LINE : CLEAR_LINE;
  if (!asserted) {
    if (!(m_fcw & F_NVIE)) {
      m_irq_req &= ~Z8000_NVI;
    }
    return;
  }
  if (m_fcw & F_NVIE) {
    m_irq_req |= Z8000_NVI;
  }
}

int Z8002::run(int cycles) {
  m_icount = cycles;
  do {
    if (m_irq_req) {
      Interrupt();
    }
    m_ppc = m_pc;
    if (m_halt) {
      m_icount = 0;
      break;
    }

    m_op[0] = RDOP();
    m_op_valid = 1;
    const Z8000_init &exec = table[rowOf(m_tables, (uint16_t)m_op[0])];
    m_icount -= exec.cycles;
    (this->*exec.opcode)();
    m_op_valid = 0;
  } while (m_icount > 0);
  return cycles - m_icount;
}
