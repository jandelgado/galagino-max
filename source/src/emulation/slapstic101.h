#ifndef SLAPSTIC101_H
#define SLAPSTIC101_H

#include <stdint.h>

// Atari slapstic 137412-101 (MAME atari/slapstic.cpp, slapstic101 table,
// 8 bit bus, 13 address lines) on the 8 KB window at BASE: Tetris 0x6000,
// Empire Strikes Back 0x8000. MAME taps every bus access, read or write,
// anywhere in the address space: call access() for each one, after the
// access itself. Tetris uses reset, direct and bitwise switching; alt is
// kept so BASE + 0x1exx accesses break sequences as in MAME.
template <uint16_t BASE> class Slapstic101 {
public:
  void reset() {
    state = IDLE;
    cur = 3;
    loaded = 0;
  }

  uint8_t bank() const { return cur; }

  // state and bank in one byte: changes whenever either changes
  uint8_t key() const { return (uint8_t)(state << 2 | cur); }

  // true while an access outside the window changes the state (alt
  // sequence): then every access must reach access()
  bool watchesAll() const { return state == ALT_VALID || state == ALT_SELECT; }

  // idle: only an access to BASE itself changes the state
  bool idle() const { return state == IDLE; }

  // inlined into the machine's bus handlers (IRAM)
  inline __attribute__((always_inline)) void access(uint16_t a) {
    if (a == RESET) { // every state, including active, goes (or stays) active
      state = ACTIVE;
      return;
    }
    switch (state) {
      case IDLE:
        return;
      case ACTIVE:
        // direct: BASE + 0x80, 0x90, 0xa0, 0xb0 select bank 0..3
        if ((a & 0xffcf) == (RESET | 0x0080)) {
          cur = (a >> 4) & 3;
          state = IDLE;
          return;
        }
        if (in(a, 0x1f00, 0x1e00)) {
          state = ALT_VALID;
        } else if (in(a, 0x1ff0, 0x1540)) {
          state = BIT_LOAD;
        }
        return;
      case ALT_VALID: // the 2nd alt access must be outside the range
        state = (!inside(a) && (a & 0x1fff) == 0x1fff) ? ALT_SELECT : ACTIVE;
        return;
      case ALT_SELECT:
        if (in(a, 0x1ffc, 0x1b5c)) {
          loaded = a & 3;
          state = ALT_COMMIT;
        } else {
          state = ACTIVE;
        }
        return;
      case ALT_COMMIT:
        if (in(a, 0x1fcf, 0x0080)) {
          cur = loaded;
          state = IDLE;
        }
        return;
      case BIT_LOAD:
        if (in(a, 0x1fcf, 0x0080)) {
          loaded = cur;
          state = BIT_ODD;
        }
        return;
      case BIT_ODD:
      case BIT_EVEN:
        bit_set(a);
        return;
    }
  }

private:
  enum State : uint8_t { IDLE, ACTIVE, ALT_VALID, ALT_SELECT, ALT_COMMIT, BIT_LOAD, BIT_ODD, BIT_EVEN };
  static const uint16_t RESET = BASE;
  static const uint16_t RANGE_MASK = 0xe000; // ~(window size - 1)
  static_assert((BASE & ~RANGE_MASK) == 0, "window on an 8 KB boundary");

  static bool inside(uint16_t a) { return (a & RANGE_MASK) == RESET; }
  static bool in(uint16_t a, uint16_t mask, uint16_t value) {
    return (a & (RANGE_MASK | mask)) == (RESET | value);
  }

  // bit ops alternate between odd and even meaning (slapstic101 bit3*)
  void bit_set(uint16_t a) {
    if (in(a, 0x1ff8, 0x1550)) {
      cur = loaded;
      state = IDLE;
      return;
    }
    // MAME tests 0x1540..0x1543 with mask 0x1ff3: bits 2-3 don't care
    if (!in(a, 0x1ff0, 0x1540)) {
      return;
    }
    // odd: 0 clear b0, 1 set b0, 2 clear b1, 3 set b1; even: reversed
    const uint8_t op = state == BIT_ODD ? (a & 3) : 3 - (a & 3);
    const uint8_t bit = op & 2 ? 2 : 1;
    loaded = op & 1 ? (loaded | bit) : (loaded & ~bit);
    state = state == BIT_ODD ? BIT_EVEN : BIT_ODD;
  }

  State state = IDLE;
  uint8_t cur = 3, loaded = 0;
};

#endif
