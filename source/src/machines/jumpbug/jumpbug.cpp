#include "../../catalog.h"
#ifdef GAME_JUMPBUG

#include "jumpbug.h"
#include "jumpbug_dipswitches.h"
#include "jumpbug_logo.h"
#include "jumpbug_rom.h"
#include "jumpbug_tilemap.h"
#include "jumpbug_spritemap.h"
#include "jumpbug_cmap.h"
#include "../../emulation/input.h"
#include "../../emulation/z80_step.h"

// 3.072 MHz, 384 x 264 pixel clocks of 6.144 MHz a frame
static const int32_t CYCLES_PER_FRAME = 50688;

// MAME draws stars up to native x 231, panel line 247: the status lines
// below stay without
static const uint8_t STARS_END_ROW = 31;

// asset layout: CPU 0x8000 follows 0x3fff
static const uint16_t ROM_LOW_SIZE = 0x4000;

jumpbug::jumpbug()
  : jumpbug_rom(jumpbug_rom_blob),
    jumpbug_spritemap(jumpbug_spritemap_blob),
    jumpbug_tilemap(jumpbug_tilemap_blob) {}

void jumpbug::start() {
  static_assert(OBJRAM_OFS + 0x100 <= RAMSIZE, "RAMSIZE is too low");

  const unsigned char *rom = jumpbug_rom.data();
  map.mapRead(0x0000, 0x3fff, rom);
  map.mapRead(0x8000, 0xa7ff, rom + ROM_LOW_SIZE);
  map.mapRead(0x4000, 0x47ff, memory + RAM_OFS);
  map.mapWrite(0x4000, 0x47ff, memory + RAM_OFS);
  for (uint16_t base = 0x4800; base < 0x5000; base += 0x400) {
    map.mapRead(base, base + 0x3ff, memory + VRAM_OFS);
    map.mapWrite(base, base + 0x3ff, memory + VRAM_OFS);
  }
  selectCpu(0, map);

  setBoard({jumpbug_tilemap.data(), jumpbug_spritemap.data(), jumpbug_colormap, video.vram,
            video.objram, COLOR_DIRECT, SCROLL_PLAIN});
  stars.init();
}

uint8_t jumpbug::portIn0() const {
  const unsigned char keymask = input->buttons_get();
  uint8_t in = JUMPBUG_DIP_IN0;
  if (keymask & BUTTON_COIN)  in |= 0x01;
  if (keymask & BUTTON_LEFT)  in |= 0x04;
  if (keymask & BUTTON_RIGHT) in |= 0x08;
  if (keymask & BUTTON_FIRE)  in |= 0x10;
  if (keymask & BUTTON_DOWN)  in |= 0x40;
  if (keymask & BUTTON_UP)    in |= 0x80;
  return in;
}

// The game checks these every frame
uint8_t jumpbug::protection(uint16_t addr) {
  switch (addr) {
    case 0xb114: return 0x4f;
    case 0xb118: return 0xd3;
    case 0xb214: return 0xcf;
    case 0xb235: return 0x02;
    default:     return 0xff;
  }
}

unsigned char jumpbug::ioRead(unsigned short addr) {
  switch (addr & 0xf800) {
    case 0x5000: return memory[OBJRAM_OFS + (addr & 0xff)];
    case 0x6000: return portIn0();
    case 0x6800: return JUMPBUG_DIP_IN1 | (input->buttons_get() & BUTTON_START ? 0x01 : 0);
    case 0x7000: return JUMPBUG_DIP_IN2;
    case 0xb000:
    case 0xb800: return protection(addr);
    default:     return 0xff;
  }
}

void jumpbug::ioWrite(unsigned short addr, unsigned char value) {
  switch (addr & 0xf800) {
    case 0x5000:
      memory[OBJRAM_OFS + (addr & 0xff)] = value;
      return;

    case 0x5800:
      if ((addr & 0xff00) == 0x5900) {
        ayAddress = value;
      } else if ((addr & 0xff00) == 0x5800 && ayAddress < Ay8910::REG_COUNT) {
        ay[0].write(ayAddress, value);
      }
      return;

    case 0x6000: {
      const uint8_t reg = addr & 7;
      if (reg >= 2 && reg <= 6) {
        gfxBank[reg - 2] = value & 1;
      }
      return;
    }

    case 0x7000:
      if ((addr & 7) == 1) {
        irq_enable[0] = value & 1;
      } else if ((addr & 7) == 4) {
        starsEnabled = value & 1;
        game_started = 1;  // first written when the boot is done
      }
      return;
  }
}

void jumpbug::run_frame() {
  cycles += CYCLES_PER_FRAME;
  while (cycles > 0) {
    cycles -= z80StepCycles(cpu[0]);
  }

  if (starsEnabled) {
    starScroll = (starScroll + 1) % 288;
  }

  vblank.publish([this](VideoState &v) {
    memcpy(v.vram, memory + VRAM_OFS, sizeof(v.vram));
    memcpy(v.objram, memory + OBJRAM_OFS, sizeof(v.objram));
    memcpy(v.gfxBank, gfxBank, sizeof(v.gfxBank));
    v.starsEnabled = starsEnabled;
    v.starScroll = starScroll;
  });

  if (irq_enable[0]) {
    IntZ80(&cpu[0], INT_NMI);
  }
}

void jumpbug::prepare_frame() {
  vblank.read(video);
  scanSprites(video.objram + SPRITE_OFS);
  scanBullets(video.objram + BULLET_OFS, BULLET_Y);

  // graphics bank: tile codes 0x80-0xbf and sprite codes 0x20-0x2f move to
  // one of 8 blocks after the first 256 tiles / 64 sprites
  const uint8_t *g = video.gfxBank;
  if (!g[2]) {
    setTileBank(0);
    return;
  }
  const uint8_t block = g[0] | g[1] << 1 | (g[4] ^ 1) << 2;
  setTileBank(0x100 + (block << 6));
  for (uint8_t s = 0; s < active_sprites; s++) {
    if ((sprite[s].code & 0x30) == 0x20) {
      sprite[s].code = 0x40 + (block << 4) + (sprite[s].code & 0x0f);
    }
  }
}

void jumpbug::render_row(short row) {
  if (row <= 1 || row >= 34) {
    return;
  }

  if (video.starsEnabled && row < STARS_END_ROW) {
    stars.drawScrolled(rowStrip(row), video.starScroll);
  }
  drawTiles(row);
  drawSprites(row);
  drawBullets(row, DOTS);
}

const Logo &jumpbug::logo() {
  return jumpbug_logo;
}

#ifdef LED_PIN
static constexpr CRGB LOGO_RED = CRGB(0xe00000), LOGO_CYAN = CRGB(0x00c3d9);

// the red bug bounces over cyan
void jumpbug::gameLeds(CRGB *leds) {
  static constexpr LedDotFx DOT = {8, LedPath::BOUNCE, LOGO_RED, LED_BLACK,
                                   {LOGO_CYAN, LOGO_CYAN, LOGO_CYAN, LOGO_CYAN,
                                    LOGO_CYAN, LOGO_CYAN, LOGO_CYAN}};
  ledDot(leds, led_state, DOT);
}

const CRGB jumpbug::MENU_LEDS[NUM_LEDS] = {LOGO_CYAN, LOGO_CYAN, LOGO_RED, LOGO_RED,
                                           LOGO_RED, LOGO_CYAN, LOGO_CYAN};
#endif

#endif  // GAME_JUMPBUG
