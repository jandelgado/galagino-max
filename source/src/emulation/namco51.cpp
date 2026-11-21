#include "namco51.h"

// own namespace: host tests compile several chip sources as one unit
namespace n51 {
// commands (MAME namco51.cpp, pre-MCU)
static const uint8_t COINAGE = 1, CREDIT_MODE = 2, JOY_PLAIN = 3, JOY_REMAP = 4, SWITCH_MODE = 5;
static const uint8_t COMMAND_MASK = 7;
static const uint8_t COINAGE_BYTES = 4;
static const uint8_t MAX_CREDITS = 99, FREE_PLAY = 100;
static const uint8_t TEST_REPLY = 0xbb;
static const uint8_t READS = 3;   // bytes per mode cycle

// port[2] | port[3] << 4, active high after inversion
static const uint8_t START1 = 0x04, START2 = 0x08, COIN1 = 0x10, COIN2 = 0x20, SERVICE = 0x40;
static const uint8_t TEST = 0x08;   // port[3], active low
static const uint8_t JOY_MAP[16] = {0xf, 0xe, 0xd, 0x5, 0xc, 0x9, 0x7, 0x6,
                                    0xb, 0x3, 0xa, 0x4, 0x1, 0x2, 0x0, 0x8};
} // namespace n51

void Namco51::reset() {
  *this = Namco51();
}

void Namco51::write(uint8_t v) {
  v &= n51::COMMAND_MASK;
  if (coinCreditBytes) {
    switch (coinCreditBytes--) {
      case 4: coinsPerCredit[0] = v; break;
      case 3: creditsPerCoin[0] = v; break;
      case 2: coinsPerCredit[1] = v; break;
      case 1: creditsPerCoin[1] = v; break;
    }
    return;
  }

  switch (v) {
    case n51::COINAGE:
      coinCreditBytes = n51::COINAGE_BYTES;
      credits = 0;
      break;
    case n51::CREDIT_MODE:
      mode = CREDIT;
      inCount = 0;
      break;
    case n51::JOY_PLAIN: remapJoy = false; break;
    case n51::JOY_REMAP: remapJoy = true; break;
    case n51::SWITCH_MODE:
      mode = SWITCH;
      inCount = 0;
      break;
    default: break;
  }
}

uint8_t Namco51::read(const uint8_t port[4]) {
  const uint8_t phase = inCount++ % n51::READS;

  if (mode == SWITCH) {
    switch (phase) {
      case 0: return (uint8_t)(port[2] | (port[3] << 4));
      case 1: return (uint8_t)(port[0] | (port[1] << 4));
      default: return 0xff;   // MAME (MCU program): 0xff; QUALIFIER: 0 delays the attract 1 s
    }
  }

  if (phase == 0) {
    return readCredits(port);
  }
  return readStick(phase - 1, port);
}

// coins and starts on every credit read; a start press ends credit mode
uint8_t Namco51::readCredits(const uint8_t port[4]) {
  const uint8_t in = (uint8_t)~(port[2] | (port[3] << 4));
  const uint8_t pressed = (uint8_t)((in ^ lastCoins) & in);
  lastCoins = in;

  if (coinsPerCredit[0] == 0) {
    credits = n51::FREE_PLAY;
  } else if (credits < n51::MAX_CREDITS) {
    for (uint8_t c = 0; c < 2; c++) {
      if (!(pressed & (c ? n51::COIN2 : n51::COIN1))) {
        continue;
      }
      if (++coins[c] >= coinsPerCredit[c]) {
        credits += creditsPerCoin[c];
        coins[c] -= coinsPerCredit[c];
      }
    }
    if (pressed & n51::SERVICE) {
      credits++;
    }
  }

  if (mode == CREDIT) {
    if ((pressed & n51::START1) && credits >= 1) {
      credits--;
      mode = PLAYING;
    } else if ((pressed & n51::START2) && credits >= 2) {
      credits -= 2;
      mode = PLAYING;
    }
  }

  if (~port[3] & n51::TEST) {
    return n51::TEST_REPLY;
  }
  return (uint8_t)((credits / 10) * 16 + credits % 10);
}

// stick of a player, button edge (b4) and level (b5), active low
uint8_t Namco51::readStick(uint8_t player, const uint8_t port[4]) {
  uint8_t joy = port[player];
  const uint8_t button = player ? 0x02 : 0x01;
  const uint8_t in = (uint8_t)(~port[2] & 0x0f);
  const uint8_t toggle = in ^ lastButtons;
  lastButtons = (uint8_t)((lastButtons & ~button) | (in & button));
  if (remapJoy) {
    joy = n51::JOY_MAP[joy];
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
