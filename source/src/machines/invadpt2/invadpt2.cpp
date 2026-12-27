#include "../../catalog.h"
#ifdef GAME_INVADPT2

#include "invadpt2.h"
#include "invadpt2_dipswitches.h"
#include "invadpt2_rom.h"
#include "invadpt2_colors.h"

// CPU ROM: 0000-1fff, then 4000-47ff
static constexpr uint16_t HIGH_ROM = 0x4000, HIGH_ROM_SIZE = 0x0800, HIGH_ROM_OFFSET = 0x2000;

// IN0: nothing connected but pull-ups
static constexpr uint8_t IN0_IDLE = 0xf4;
// IN1 against Space Invaders: coin active low, bit 3 low, bit 7 high; no
// second player start
static constexpr uint8_t IN1_START2 = 0x02, IN1_INVERTED = 0x89;
// IN2: stick and fire, beside the DIP switches
static constexpr uint8_t IN2_CONTROLS = 0x70;

static constexpr uint8_t OUT3_RED = 0x04, OUT3_SOUND_ON = 0x20;
static constexpr uint8_t OUT5_COLOR_MAP = 0x20;

static constexpr uint16_t COLOR_MAP_SIZE = 0x400;
static constexpr uint8_t CELL_COLS = 32;   // cells per native line
static constexpr uint8_t FIRST_CELL_ROW = 4;   // the maps start 32 lines above the video RAM

// PROM color: bit 0 red, 1 blue, 2 green
static const uint16_t PALETTE[8] = {0x0000, 0x00f8, 0x1f00, 0x1ff8, 0xe007, 0xe0ff, 0xff07, 0xffff};

invadpt2::invadpt2()
  : spaceinvaders(invadpt2_rom_blob),
    invadpt2_colors(invadpt2_colors_blob),
    colors(invadpt2_colors.data()) { }

void invadpt2::reset() {
  spaceinvaders::reset();
  screen_red = false;
  sound_on = false;
  port5 = 0;
}

// The board ignores A15. 4800-5fff has no ROM and is never read.
void invadpt2::start(void) {
  spaceinvaders::start();
  const uint8_t *high = spaceinvaders_rom.data() + HIGH_ROM_OFFSET;
  map.mapRead(HIGH_ROM, HIGH_ROM + HIGH_ROM_SIZE - 1, high);
  map.mapRead(0x8000 + HIGH_ROM, 0x8000 + HIGH_ROM + HIGH_ROM_SIZE - 1, high);
}

unsigned char invadpt2::inZ80(unsigned short Port) {
  const uint8_t v = spaceinvaders::inZ80(Port);
  switch (Port & 0xff) {
    case 0: return IN0_IDLE;
    case 1: return (v & ~IN1_START2) ^ IN1_INVERTED;
    case 2: return (v & IN2_CONTROLS) | INVADPT2_DIP;
  }
  return v;
}

void invadpt2::outZ80(unsigned short Port, unsigned char Value) {
  switch (Port & 0xff) {
    case 3:
      screen_red = Value & OUT3_RED;
      sound_on = Value & OUT3_SOUND_ON;
      soundregs[0] = sound_on ? Value : 0;
      break;
    case 5:
      port5 = Value;
      break;
    default:
      spaceinvaders::outZ80(Port, Value);
      return;
  }
  soundregs[1] = sound_on ? port5 : 0;
}

// Player column x = native line, player line y = 255 - native column: a
// strip is one byte column of the bitmap, bit 7 on top.
void invadpt2::render_row(short row) {
  static const uint8_t FIRST_STRIP = 2, LAST_STRIP = 33, WIDTH = 224;
  if (row < FIRST_STRIP || row > LAST_STRIP) {
    return;
  }

  const uint8_t col = LAST_STRIP - row;
  const uint8_t *vram = memory + VRAM_OFFSET + col;
  const uint8_t *cell = colors + FIRST_CELL_ROW * CELL_COLS + col;
  if (port5 & OUT5_COLOR_MAP) {
    cell += COLOR_MAP_SIZE;
  }

  uint16_t *dst = frame_buffer;
  for (uint8_t tile = 0; tile < WIDTH / 8; tile++, cell += CELL_COLS) {
    const uint16_t color = screen_red ? COL_RED : PALETTE[*cell];
    for (uint8_t x = 0; x < 8; x++, vram += CELL_COLS, dst++) {
      uint8_t bits = *vram;
      for (uint16_t *p = dst; bits; bits <<= 1, p += WIDTH) {
        if (bits & 0x80) {
          *p = color;
        }
      }
    }
  }
}

#ifdef LED_PIN
// logo colors (logos/invadpt2.png): green letters, yellow PART II
static constexpr CRGB INVADPT2_LED_GREEN(0x6ba044), INVADPT2_LED_YELLOW(0xffef5b);

const CRGB invadpt2::MENU_LEDS[NUM_LEDS] = {
    INVADPT2_LED_GREEN, INVADPT2_LED_GREEN, INVADPT2_LED_YELLOW, INVADPT2_LED_YELLOW,
    INVADPT2_LED_YELLOW, INVADPT2_LED_GREEN, INVADPT2_LED_GREEN};

// red with the screen: the base explodes
void invadpt2::gameLeds(CRGB *leds) {
  ledSolidIf(leds, screen_red, LED_RED, MENU_LEDS);
}
#endif

#endif // GAME_INVADPT2
