#include "../../catalog.h"
#if defined(GAME_GALAXIAN) || defined(GAME_MOONCRESTA) || defined(GAME_SCRAMBLE) || \
    defined(GAME_SUPERCOBRA) || defined(GAME_TURTLES) || defined(GAME_AMIDAR) ||   \
    defined(GAME_JUMPBUG)

#include "galaxian_stars.h"

static const int STAR_LINES = 288;  // panel lines the field scrolls through
static const int STAR_TOP = 16;     // first visible line

// 8-bit R, G, B to RGB565, byte-swapped for the SPI display
static unsigned short starColor(uint8_t r, uint8_t g, uint8_t b) {
  const unsigned short c = ((r & 0xF8) << 8) | ((g & 0xFC) << 3) | (b >> 3);
  return (c >> 8) | (c << 8);
}

void GalaxianStars::init(void) {
  // MAME algorithm: 17-bit LFSR, period 2^17-1 = 131071
  // Stars visible when upper 8 bits == 0xFF and bit 0 == 0
  // Color from bits 3-8 (6-bit, 64 colors)
  static const uint8_t starmap[4] = {0, 150, 200, 255};

  unsigned short lut[64];
  for (int i = 0; i < 64; i++) {
    const uint8_t r = starmap[((i >> 4) & 2) | ((i >> 5) & 1)];
    const uint8_t g = starmap[((i >> 2) & 2) | ((i >> 3) & 1)];
    const uint8_t b = starmap[((i >> 0) & 2) | ((i >> 1) & 1)];
    lut[i] = starColor(r, g, b);
  }

  count = 0;
  uint32_t shiftreg = 0;
  for (int i = 0; i < 131071 && count < MAX_STARS; i++) {
    if ((shiftreg & 0x1fe01) == 0x1fe00) {
      const int color = (~shiftreg >> 3) & 0x3f;
      const int x = (i % 512) / 2;
      const int y = i / 512;

      // 90° rotation to the panel
      const int gx = 255 - y;
      const int gy = x + STAR_TOP;
      if (((y ^ (x >> 3)) & 1) && gx >= 0 && gx < 224 && gy >= STAR_TOP && gy < STAR_LINES) {
        stars[count].x = gx;
        stars[count].y = gy;
        stars[count].color = lut[color];
        count++;
      }
    }
    shiftreg = (shiftreg >> 1) | ((((shiftreg >> 12) ^ ~shiftreg) & 1) << 16);
  }
}

void GalaxianStars::drawScrolled(const blit::Strip &strip, uint16_t offset) const {
  const int16_t width = strip.width;

  for (uint16_t i = 0; i < count; i++) {
    int y = ((int)stars[i].y + offset) % STAR_LINES;
    if (y < STAR_TOP) {
      y += STAR_LINES - STAR_TOP;
    }

    y -= strip.top;
    if (y < 0 || y >= blit::LINES || stars[i].x >= width) {
      continue;
    }

    unsigned short &pixel = strip.pixels[y * width + stars[i].x];
    if (pixel == 0) {
      pixel = stars[i].color;
    }
  }
}

void GalaxianStars::drawEvery(const blit::Strip &strip, uint8_t n) const {
  const int16_t width = strip.width;

  for (uint16_t i = 0; i < count; i += n) {
    const int y = stars[i].y - strip.top;
    if (y < 0 || y >= blit::LINES || stars[i].x >= width) {
      continue;
    }
    strip.pixels[y * width + stars[i].x] = stars[i].color;
  }
}

#endif
