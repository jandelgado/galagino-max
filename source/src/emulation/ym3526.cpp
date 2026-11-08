#include "ym3526.h"
#include "../hal/hal_attr.h"
#include "ym3526fm.h"

static const uint8_t REG_TIMER1 = 0x02;
static const uint8_t REG_TIMER2 = 0x03;
static const uint8_t REG_MODE = 0x04;
static const uint8_t MODE_IRQ_RESET = 0x80;
static const uint8_t MODE_START_T1 = 0x01;
static const uint8_t MODE_START_T2 = 0x02;

void Ym3526::reset() {
  addr = 0;
  t1_val = 0;
  t2_val = 0;
  mode = 0;
  status = 0;
  t1_run = false;
  t2_run = false;
  t1_left = 0;
  t2_left = 0;
  clocks = 0;
}

void HAL_HOT_CODE Ym3526::writeData(uint8_t value) {
  switch (addr) {
  case REG_TIMER1:
    t1_val = value;
    return;
  case REG_TIMER2:
    t2_val = value;
    return;
  case REG_MODE:
    writeMode(value);
    return;
  default:
    break;
  }
  if (fm) {
    fm->writeData(addr, value);
  }
}

// fm_engine_base::engine_mode_write. b7 only clears the flags (the other
// bits keep their old value); else mask bits clear their flag too, and the
// start bits start a stopped timer or stop it. A running timer keeps its
// period until the overflow reloads it.
void Ym3526::writeMode(uint8_t value) {
  if (value & MODE_IRQ_RESET) {
    mode |= MODE_IRQ_RESET;
    status &= ~STATUS_FLAGS;
    updateIrq();
    return;
  }
  mode = value;
  status &= ~(value & (STATUS_T1 | STATUS_T2));
  updateIrq();

  // timer 2's first period is short by the x16 divider's phase
  const uint32_t ticks = clocks / CYCLES_PER_TICK;
  if (!(value & MODE_START_T2)) {
    t2_run = false;
  } else if (!t2_run) {
    t2_run = true;
    t2_left = period2() - (ticks % T2_DIVIDER) * CYCLES_PER_TICK;
  }

  if (!(value & MODE_START_T1)) {
    t1_run = false;
  } else if (!t1_run) {
    t1_run = true;
    t1_left = period1();
  }
}

// engine_check_interrupts: IRQ while an unmasked flag is set
void Ym3526::updateIrq() {
  if (status & (STATUS_T1 | STATUS_T2) & ~statusMask()) {
    status |= STATUS_IRQ;
  } else {
    status &= ~STATUS_IRQ;
  }
}

// one timer over cycles: flag per overflow, reload from the register
uint32_t HAL_HOT_CODE Ym3526::run(uint32_t cycles, uint32_t left, uint8_t flag) {
  while (cycles >= left) {
    cycles -= left;
    status |= flag;
    updateIrq();
    left = flag == STATUS_T1 ? period1() : period2();
  }
  return left - cycles;
}

void HAL_HOT_CODE Ym3526::tick(uint32_t cycles) {
  clocks = (clocks + cycles) % (T2_DIVIDER * CYCLES_PER_TICK);
  if (t1_run) {
    t1_left = run(cycles, t1_left, STATUS_T1);
  }
  if (t2_run) {
    t2_left = run(cycles, t2_left, STATUS_T2);
  }
}

uint32_t Ym3526::cyclesToIrq() const {
  uint32_t next = UINT32_MAX;
  if (t1_run && !(statusMask() & STATUS_T1)) {
    next = t1_left;
  }
  if (t2_run && !(statusMask() & STATUS_T2) && t2_left < next) {
    next = t2_left;
  }
  return next;
}
