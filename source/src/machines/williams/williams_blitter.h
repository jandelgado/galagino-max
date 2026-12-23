#ifndef WILLIAMS_BLITTER_H
#define WILLIAMS_BLITTER_H

#include <stdint.h>

// Williams Special Chip 1 (Robotron, Joust), MAME williamsblitter.cpp.
// Registers 0xca00-0xca07; writing control (0) runs the whole blit at once
// and returns the 6809 cycles the chip halted the CPU for.
// Bus: read() = CPU view (ROM overlay), readVram() = RAM below 0xc000,
// write() = CPU write path.
class Sc1Blitter {
public:
  void reset() { *this = Sc1Blitter(); }

  template <class Bus> __attribute__((always_inline)) uint32_t write(uint8_t reg, uint8_t val, Bus &bus) {
    switch (reg & 7) {
      case 0: control = val; return blit(bus);
      case 1: solid = val; break;
      case 2: src = (src & 0x00ff) | (val << 8); break;
      case 3: src = (src & 0xff00) | val; break;
      case 4: dst = (dst & 0x00ff) | (val << 8); break;
      case 5: dst = (dst & 0xff00) | val; break;
      case 6: width = val; break;
      default: height = val; break;
    }
    return 0;
  }

private:
  static const uint8_t SRC_STRIDE_256 = 0x01, DST_STRIDE_256 = 0x02, SLOW = 0x04;
  static const uint8_t FG_ONLY = 0x08, SOLID = 0x10, SHIFT = 0x20;
  static const uint8_t NO_ODD = 0x40, NO_EVEN = 0x80;
  static const uint8_t SIZE_XOR = 4;  // SC1 bug: width and height XOR 4

  static uint16_t nextRow(uint16_t start, int adv, bool stride256) {
    if (stride256) {
      return (start & 0xff00) | ((start + adv) & 0xff);  // X does not wrap
    }
    return start + adv;
  }

  // Bytes of the destination a blit keeps, by which nibbles of the source
  // byte are 0. Even pixel = high nibble. A 0 source nibble in
  // foreground-only mode is transparent; NO_EVEN/NO_ODD skip a nibble.
  struct KeepMasks {
    uint8_t mask[4];  // index: EVEN_ZERO | ODD_ZERO

    uint8_t of(uint8_t data) const {
      return mask[((data & 0xf0) ? 0 : EVEN_ZERO) | ((data & 0x0f) ? 0 : ODD_ZERO)];
    }
  };
  static const uint8_t EVEN_ZERO = 2, ODD_ZERO = 1;

  KeepMasks keepMasks() const {
    const bool fg = control & FG_ONLY;
    KeepMasks k;
    for (uint8_t zero = 0; zero < 4; zero++) {
      const bool even = (fg && (zero & EVEN_ZERO)) ? (control & NO_EVEN) : !(control & NO_EVEN);
      const bool odd = (fg && (zero & ODD_ZERO)) ? (control & NO_ODD) : !(control & NO_ODD);
      k.mask[zero] = (even ? 0x00 : 0xf0) | (odd ? 0x00 : 0x0f);
    }
    return k;
  }

  // Robotron clears and draws with up to 20000 bytes per frame: nothing
  // about the mode is decided per byte. Inlined: runs where its caller does.
  template <class Bus> __attribute__((always_inline)) uint32_t blit(Bus &bus) {
    int w = width ^ SIZE_XOR, h = height ^ SIZE_XOR;
    if (w == 0) {
      w = 1;
    }
    if (h == 0) {
      h = 1;
    }
    const bool sStride = control & SRC_STRIDE_256, dStride = control & DST_STRIDE_256;
    const int sxadv = sStride ? 0x100 : 1, syadv = sStride ? 1 : w;
    const int dxadv = dStride ? 0x100 : 1, dyadv = dStride ? 1 : w;
    const bool shift = control & SHIFT, useSolid = control & SOLID;
    const uint8_t color = solid;
    const KeepMasks keep = keepMasks();

    uint16_t sstart = src, dstart = dst;
    uint32_t shifted = 0;
    for (int y = 0; y < h; y++) {
      uint16_t s = sstart, d = dstart;
      for (int x = 0; x < w; x++) {
        uint8_t data = bus.read(s);
        if (shift) {
          shifted = (shifted << 8) | data;
          data = (uint8_t)(shifted >> 4);
        }

        const uint8_t k = keep.of(data);
        const uint8_t value = useSolid ? color : data;
        bus.write(d, (bus.readVram(d) & k) | (value & ~k));
        s += sxadv;
        d += dxadv;
      }
      dstart = nextRow(dstart, dyadv, dStride);
      sstart = nextRow(sstart, syadv, sStride);
    }

    // bus time at 4 MHz, MAME estimate
    const uint32_t accesses = 2u * w * h;
    const uint32_t clocks = 4 + ((control & SLOW) ? 4 * (accesses + 2) : 2 * (accesses + 3));
    return (clocks + 3) / 4;
  }

  uint8_t control = 0, solid = 0, width = 0, height = 0;
  uint16_t src = 0, dst = 0;
};

#endif
