#include "defender_board.h"

// zeroed CMOS: "press advance with switch set for auto" shows at frames
// ~720-780 (MAME and host boot test agree)
static const uint16_t ADVANCE_FRAME = 750;

const BoardConfig DefenderBoard::CONFIG = { 6, 1, 0xff, 0xf800, ADVANCE_FRAME, 20, 0, 0 };

// I/O view decode (defender_main_map): mirrors 0x3e0 / 0x300
static const uint16_t IO_PAL_MASK = 0xfc10, IO_PAL = 0xc000;
static const uint16_t IO_CMOS_MASK = 0xfc00, IO_CMOS = 0xc400, IO_COUNTER = 0xc800;
static const uint16_t IO_PIA_MASK = 0xfc18, IO_PIA = 0xcc00, IO_PIA0_BIT = 0x0004;
static const uint16_t BANK_SELECT_END = 0xe000;

DefenderBoard::DefenderBoard(Ram *ram, uint8_t *scanA, uint8_t *scanB, const uint8_t *m,
                             const uint8_t *b, const uint8_t *s, unsigned int action)
  : WilliamsBoard(CONFIG, ram, scanA, scanB, s), mainRom(m), bankedRom(b), actionKey(action) {}

void DefenderBoard::mapRom() {
  bank = 0;
  mapBank();
  mem.mapRead(ROM_BASE, ROM_BASE + ROM_SIZE - 1, mainRom);
}

// 0xc000-0xcfff: ROM pages 1-7; bank 0 (I/O) and 8-15 stay with readHigh
void DefenderBoard::mapBank() {
  if (bank == 0 || bank > PAGES) {
    mem.unmap(RAM_SIZE, ROM_BASE - 1);
    return;
  }
  mem.mapRead(RAM_SIZE, ROM_BASE - 1, bankedRom + (bank - 1) * PAGE_SIZE);
}

uint8_t DefenderBoard::readHigh(uint16_t addr) {
  if (addr >= ROM_BASE) {
    return mainRom[addr - ROM_BASE];
  }
  if (bank == 0) {
    return readIo(addr);
  }
  if (bank <= PAGES) {
    return bankedRom[(bank - 1) * PAGE_SIZE + (addr & (PAGE_SIZE - 1))];
  }
  return 0;  // banks 8-15 unmapped
}

uint8_t DefenderBoard::readIo(uint16_t addr) {
  if ((addr & IO_CMOS_MASK) == IO_CMOS) {
    return cmosRead(addr);
  }
  if ((addr & IO_CMOS_MASK) == IO_COUNTER) {
    return videoCounter();
  }
  if ((addr & IO_PIA_MASK) == IO_PIA) {
    return piaRead((addr & IO_PIA0_BIT) ? 0 : 1, addr & 3);
  }
  return 0;  // palette and video control are write only
}

void DefenderBoard::writeHigh(uint16_t addr, uint8_t val) {
  if (addr >= ROM_BASE) {
    if (addr < BANK_SELECT_END) {
      bank = val & BANK_MASK;
      mapBank();
    }
    return;
  }
  if (bank == 0) {
    writeIo(addr, val);  // ROM pages ignore writes
  }
}

// video control (cocktail flip) and the watchdog are ignored
void DefenderBoard::writeIo(uint16_t addr, uint8_t val) {
  if ((addr & IO_PAL_MASK) == IO_PAL) {
    paletteWrite(addr & 15, val);
  } else if ((addr & IO_CMOS_MASK) == IO_CMOS) {
    cmosWrite(addr, val);
  } else if ((addr & IO_PIA_MASK) == IO_PIA) {
    piaWrite((addr & IO_PIA0_BIT) ? 0 : 1, addr & 3, val);
  }
}

void DefenderBoard::frameInputs() {
  const bool left = DefenderControls::facingLeft(ram[DefenderControls::RAM_DIRECTION]);
  inputs = controls.update(keys(), left, actionKey);
  if (keys() & BOARD_KEY_START) {
    inputs |= DefenderControls::START1;
  }
}

uint8_t DefenderBoard::in0() { return inputs & 0xff; }
uint8_t DefenderBoard::in1() { return inputs >> 8; }
