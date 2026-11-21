#include "polepos_customs.h"


#include "../../input/buttons.h"

// IN0, active low (MAME INPUT_PORTS( polepos ))
static const uint8_t IN0_GEAR = 0x02, IN0_START = 0x04, IN0_COIN1 = 0x10;


// 53xx: 8 reads per cycle (MAME, MCU program at rest): wheel position,
// three zeros, DSWA, DSWA, DSWA low nibble << 4, DSWA
static const uint8_t N53_READS = 8, N53_STEER = 0, N53_DSWA_SHIFTED = 6, N53_FIRST_DSWA = 4;

PoleposInput poleposMapInput(uint32_t buttons, PoleposControls &state) {
  if (buttons & BUTTON_LEFT) {
    state.wheel -= STEER_STEP;
  }
  if (buttons & BUTTON_RIGHT) {
    state.wheel += STEER_STEP;
  }
  const bool up = buttons & BUTTON_UP;
  if (up && !state.upHeld) {
    state.high = !state.high;
  }
  state.upHeld = up;

  PoleposInput in;
  in.steer = state.wheel;
  in.accel = (buttons & BUTTON_FIRE) ? ACCEL_FULL : 0;
  in.brake = (buttons & (BUTTON_DOWN | BUTTON_B)) ? ACCEL_FULL : 0;
  in.gear = state.high;
  in.coin = buttons & BUTTON_EXTRA;
  return in;
}

void PoleposCustoms::reset() {
  ctrl = 0;
  timer.stop();
  sb0 = false;
  resetIo();
}

void PoleposCustoms::resetIo() {
  n51.reset();
  n53Count = 0;
}

uint8_t PoleposCustoms::in0() const {
  uint8_t v = 0xff;
  if (in.gear) {
    v &= ~IN0_GEAR;
  }
  if (!sb0) {
    v &= ~IN0_START;   // the game starts itself while SB0 is low
  }
  if (in.coin) {
    v &= ~IN0_COIN1;
  }
  return v;
}

// The first NMI comes at the next 06xx clock edge, on average half a period
// away; in read mode the 06xx suppresses it (one period more)
void PoleposCustoms::ctrlWrite(uint8_t v) {
  ctrl = v;

  // a read session starts at the chip's first byte (MAME: always 3 bytes
  // from the 51xx, 8 from the 53xx)
  if (v & CTRL_READ) {
    n51.startRead();
    n53Count = 0;
  }

  timer.ctrlWrite(v);
}

uint8_t PoleposCustoms::dataRead() {
  if (!(ctrl & CTRL_READ)) {
    return 0;   // read in write mode
  }
  uint8_t r = 0xff;
  if (ctrl & CS_51) {
    uint8_t port[4];
    ports51(port);
    r &= n51.read(port);
  }
  if (ctrl & CS_53) {
    r &= n53Read();
  }
  return r;
}

void PoleposCustoms::dataWrite(uint8_t v) {
  if (ctrl & CTRL_READ) {
    return;   // write in read mode
  }
  if (ctrl & CS_51) {
    n51.write(v);
  }
}

// MAME wiring: 51xx ports 0 / 1 = DSWB, 2 / 3 = IN0
void PoleposCustoms::ports51(uint8_t port[4]) const {
  const uint8_t in = in0();
  port[0] = dswb & 0x0f;
  port[1] = dswb >> 4;
  port[2] = in & 0x0f;
  port[3] = in >> 4;
}

// The wheel is a quadrature encoder the 53xx counts. Its program polls the
// encoder far faster than the wheel turns (MAME steering_changed_r, one
// edge per poll): the count it reports is the wheel position.
uint8_t PoleposCustoms::n53Read() {
  const uint8_t phase = n53Count++ % N53_READS;
  if (phase == N53_DSWA_SHIFTED) {
    return (uint8_t)(dswa << 4);
  }
  if (phase >= N53_FIRST_DSWA) {
    return dswa;
  }
  return phase == N53_STEER ? in.steer : 0;
}
