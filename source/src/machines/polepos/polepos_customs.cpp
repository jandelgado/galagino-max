#include "polepos_customs.h"

#include <string.h>

#include "../../input/buttons.h"

// IN0, active low (MAME INPUT_PORTS( polepos ))
static const uint8_t IN0_GEAR = 0x02, IN0_START = 0x04, IN0_COIN1 = 0x10;

// 51xx commands (MAME namco51.cpp, pre-MCU)
static const uint8_t N51_COINAGE = 1, N51_CREDIT_MODE = 2, N51_JOY_PLAIN = 3, N51_JOY_REMAP = 4,
                     N51_SWITCH_MODE = 5;
static const uint8_t N51_COINAGE_BYTES = 4;
static const uint8_t N51_MAX_CREDITS = 99, N51_FREE_PLAY = 100;
static const uint8_t N51_TEST_REPLY = 0xbb;
static const uint8_t IN_COIN1 = 0x10, IN_COIN2 = 0x20, IN_SERVICE = 0x40, IN_START1 = 0x04,
                     IN_START2 = 0x08, IN_TEST = 0x08;
static const uint8_t JOY_MAP[16] = {0xf, 0xe, 0xd, 0x5, 0xc, 0x9, 0x7, 0x6,
                                    0xb, 0x3, 0xa, 0x4, 0x1, 0x2, 0x0, 0x8};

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
  nmiCountdown = -1;
  n52 = n54 = 0;
  n52Pending = n54Pending = false;
  sb0 = false;
  resetIo();
}

void PoleposCustoms::resetIo() {
  memset(&n51, 0, sizeof(n51));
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
    n51.inCount = 0;
    n53Count = 0;
  }

  const uint8_t shift = v >> 5;
  if (!shift) {
    nmiCountdown = -1;
    return;
  }
  nmiPeriod = N06_TICK << shift;
  nmiCountdown = nmiPeriod / 2 + ((v & CTRL_READ) ? nmiPeriod : 0);
}

uint8_t PoleposCustoms::dataRead() {
  if (!(ctrl & CTRL_READ)) {
    return 0;   // read in write mode
  }
  uint8_t r = 0xff;
  if (ctrl & CS_51) {
    r &= n51Read();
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
    n51Write(v);
  }
  if (ctrl & CS_52) {
    n52 = v;
    n52Pending = true;
  }
  if (ctrl & CS_54) {
    n54 = v;
    n54Pending = true;
  }
}

void PoleposCustoms::n51Write(uint8_t v) {
  v &= 7;
  if (n51.coinCreditBytes) {
    switch (n51.coinCreditBytes--) {
      case 4: n51.coinsPerCredit[0] = v; break;
      case 3: n51.creditsPerCoin[0] = v; break;
      case 2: n51.coinsPerCredit[1] = v; break;
      case 1: n51.creditsPerCoin[1] = v; break;
    }
    return;
  }

  switch (v) {
    case N51_COINAGE:
      n51.coinCreditBytes = N51_COINAGE_BYTES;
      n51.credits = 0;
      break;
    case N51_CREDIT_MODE:
      n51.mode = N51::CREDIT;
      n51.inCount = 0;
      break;
    case N51_JOY_PLAIN: n51.remapJoy = false; break;
    case N51_JOY_REMAP: n51.remapJoy = true; break;
    case N51_SWITCH_MODE:
      n51.mode = N51::SWITCH;
      n51.inCount = 0;
      break;
    default: break;
  }
}

// Ports (pre-MCU wiring): p0/p1 = IN0 low/high nibble, p2/p3 = DSWB
// low/high nibble. Pole Position sets the coinage, then credit mode, and
// reads the credits back in BCD.
uint8_t PoleposCustoms::n51Read() {
  const uint8_t p0 = in0() & 0x0f, p1 = in0() >> 4;
  const uint8_t p2 = dswb & 0x0f, p3 = dswb >> 4;
  const uint8_t phase = n51.inCount++ % 3;

  if (n51.mode == N51::SWITCH) {
    switch (phase) {
      case 0: return (uint8_t)(p0 | (p1 << 4));
      case 1: return (uint8_t)(p2 | (p3 << 4));
      default: return 0xff;   // MAME (MCU program): 0xff; QUALIFIER: 0 delays the attract 1 s
    }
  }

  if (phase == 0) {
    const uint8_t in = (uint8_t)~(p0 | (p1 << 4));
    const uint8_t pressed = (uint8_t)((in ^ n51.lastCoins) & in);
    n51.lastCoins = in;

    if (n51.coinsPerCredit[0] == 0) {
      n51.credits = N51_FREE_PLAY;
    } else if (n51.credits < N51_MAX_CREDITS) {
      for (uint8_t c = 0; c < 2; c++) {
        if (!(pressed & (c ? IN_COIN2 : IN_COIN1))) {
          continue;
        }
        if (++n51.coins[c] >= n51.coinsPerCredit[c]) {
          n51.credits += n51.creditsPerCoin[c];
          n51.coins[c] -= n51.coinsPerCredit[c];
        }
      }
      if (pressed & IN_SERVICE) {
        n51.credits++;
      }
    }

    // a start press takes credits and ends credit mode
    if (n51.mode == N51::CREDIT) {
      if ((pressed & IN_START1) && n51.credits >= 1) {
        n51.credits--;
        n51.mode = N51::PLAYING;
      } else if ((pressed & IN_START2) && n51.credits >= 2) {
        n51.credits -= 2;
        n51.mode = N51::PLAYING;
      }
    }

    if (~p1 & IN_TEST) {
      return N51_TEST_REPLY;
    }
    return (uint8_t)((n51.credits / 10) * 16 + n51.credits % 10);
  }

  // phases 1, 2: player 1 / 2 stick from DSWB nibbles, button edge and level
  const uint8_t player = phase - 1;
  uint8_t joy = player ? p3 : p2;
  const uint8_t button = player ? 0x02 : 0x01;
  const uint8_t in = (uint8_t)(~p0 & 0x0f);
  const uint8_t toggle = in ^ n51.lastButtons;
  n51.lastButtons = (uint8_t)((n51.lastButtons & ~button) | (in & button));
  if (n51.remapJoy) {
    joy = JOY_MAP[joy];
  }
  if (player == 0) {
    joy |= ((toggle & in & 0x01) ^ 1) << 4;
    joy |= ((in & 0x01) ^ 1) << 5;
  } else {
    joy |= ((toggle & in & 0x02) ^ 2) << 3;
    joy |= ((in & 0x02) ^ 2) << 4;
  }
  return joy;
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
