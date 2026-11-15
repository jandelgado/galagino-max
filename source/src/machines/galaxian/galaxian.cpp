#include "../../catalog.h"
#ifdef GAME_GALAXIAN

#include "galaxian.h"
#include "galaxian_rom.h"
#include "galaxian_tilemap.h"
#include "galaxian_spritemap.h"
#include "galaxian_cmap.h"
#include "../../emulation/input.h"

galaxian::galaxian()
  : galaxian_rom(galaxian_rom_blob),
    galaxian_spritemap(galaxian_spritemap_blob),
    galaxian_tilemap(galaxian_tilemap_blob) { }

// 16 KB ROM, RAM at 0x4000, video RAM at 0x5000, object RAM at 0x5800; A15
// is ignored, so all of it appears again at +0x8000. Video RAM is mapped for
// reads only: one of its writes is the boot marker.
void galaxian::start(void) {
  const unsigned char *rom = galaxian_rom.data();
  static const uint16_t A15 = 0x8000;

  for (uint8_t mirror = 0; mirror < 2; mirror++) {
    const uint16_t base = mirror * A15;
    map.mapRead(base, base + 0x3fff, rom);
    map.mapRead(base + 0x4000, base + 0x47ff, memory);
    map.mapWrite(base + 0x4000, base + 0x47ff, memory);
    map.mapRead(base + 0x5000, base + 0x53ff, memory + VRAM_BASE);
    map.mapRead(base + 0x5800, base + 0x5fff, memory + OBJRAM_BASE);
    map.mapWrite(base + 0x5800, base + 0x5fff, memory + OBJRAM_BASE);
  }
  selectCpu(0, map);

  setBoard({galaxian_tilemap.data(), galaxian_spritemap.data(), galaxian_colormap, video.vram,
            video.objram, COLOR_DIRECT, SCROLL_PLAIN});
  stars.init();
}

unsigned char galaxian::ioRead(unsigned short Addr) {
  // Galaxian hardware ignores A15 — 0x8000-0xFFFF mirrors 0x0000-0x7FFF
  Addr &= 0x7FFF;

  if((Addr & 0xf800) == 0x6000) {
    unsigned char keymask = input->buttons_get();
    unsigned char retval = GALAXIAN_DIP_IN0;
    if(keymask & BUTTON_COIN)   retval |= 0x01;
    if(keymask & BUTTON_LEFT)   retval |= 0x04;
    if(keymask & BUTTON_RIGHT)  retval |= 0x08;
    if(keymask & BUTTON_FIRE)   retval |= 0x10;
    return retval;
  }

  if((Addr & 0xf800) == 0x6800) {
    unsigned char keymask = input->buttons_get();
    unsigned char retval = GALAXIAN_DIP_IN1;
    if(keymask & BUTTON_START)  retval |= 0x01;
    return retval;
  }

  if((Addr & 0xf800) == 0x7000) {
    return GALAXIAN_DIP_IN2;
  }

  // Watchdog
  if((Addr & 0xf800) == 0x7800) {
    return 0xff;
  }
  return 0xff;
}

void galaxian::ioWrite(unsigned short Addr, unsigned char Value) {
  // Galaxian hardware ignores A15 — 0x8000-0xFFFF mirrors 0x0000-0x7FFF
  Addr &= 0x7FFF;

  if((Addr & 0xfc00) == 0x5000) {
    if(!game_started && Addr == 0x5000 + 800 && Value != 0x10)
      game_started = 1;
    memory[Addr - 0x5000 + 0x0800] = Value;
    return;
  }

  if((Addr & 0xfff8) == 0x6000) {
    // 0x6000-0x6003: start lamps, coin lockout/counter (ignore)
    // 0x6004-0x6007: LFO DAC bits (4-bit value for background march sound)
    if(Addr >= 0x6004) {
      soundregs[1 + (Addr & 0x03)] = Value & 1;  // soundregs[1-4] = LFO DAC bits
    }
    return;
  }

  if((Addr & 0xfff8) == 0x6800) {
    // 0x6800-0x6807: sound latches (bit 0 only)
    // FS1,FS2,FS3,HIT,n/c,FIRE,VOL1,VOL2
    soundregs[8 + (Addr & 0x07)] = Value & 1;
    return;
  }

  if((Addr & 0xfff8) == 0x7000) {
    unsigned char offset = Addr & 0x07;
    if(offset == 1) {
      irq_enable[0] = Value & 1;  // NMI enable at 0x7001
    }
    if(offset == 4) {
      stars_enabled = (Value & 1);  // stars enable at 0x7004
    }
    return;
  }

  if((Addr & 0xf800) == 0x7800) {
    // 0x7800: pitch register for VCO (tone frequency, always active)
    soundregs[0] = Value;
    return;
  }
}

void galaxian::run_frame(void) {
  for(int i = 0; i < INST_PER_FRAME; i++) {
    StepZ80(&cpu[0]); StepZ80(&cpu[0]); StepZ80(&cpu[0]); StepZ80(&cpu[0]);
  }

  // Scroll stars: advance 1 pixel per emulated frame (slow upward scroll)
  if(stars_enabled) {
    star_scroll_offset = (star_scroll_offset + 1) % 288;
  }

  vblank.publish([this](VideoState &v) {
    memcpy(v.vram, &memory[VRAM_BASE], sizeof(v.vram));
    memcpy(v.objram, &memory[OBJRAM_BASE], sizeof(v.objram));
    v.stars_enabled = stars_enabled;
    v.star_scroll_offset = star_scroll_offset;
  });

  if(irq_enable[0]) {
    IntZ80(&cpu[0], INT_NMI);
  }
}

void galaxian::prepare_frame(void) {
  vblank.read(video);
  scanSprites(video.objram + SPRITE_OFS);
  scanBullets(video.objram + BULLET_OFS, BULLET_Y);
}

void galaxian::render_row(short row) {
  if(row <= 1 || row >= 34) return;

  // Draw stars BEFORE tiles (stars are background, tiles overwrite)
  if(video.stars_enabled) {
    stars.drawScrolled(rowStrip(row), video.star_scroll_offset);
  }

  drawTiles(row);
  drawSprites(row);
  drawBullets(row, SHELLS);
}

const Logo &galaxian::logo(void) {
  return galaxian_logo;
}

#ifdef LED_PIN
void galaxian::gameLeds(CRGB *leds) {
  static constexpr LedDotFx DOT = {33, LedPath::BOUNCE, LED_YELLOW, LED_BLACK,
                                   {LED_BLUE, LED_BLUE, LED_BLUE, LED_BLUE,
                                    LED_BLUE, LED_BLUE, LED_BLUE}};
  ledDot(leds, led_state, DOT);
}

const CRGB galaxian::MENU_LEDS[NUM_LEDS] = {LED_BLUE, LED_YELLOW, LED_BLUE, LED_YELLOW, LED_BLUE, LED_YELLOW, LED_BLUE};
#endif

#endif // GAME_GALAXIAN
