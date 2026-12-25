#include "../../catalog.h"
#ifdef GAME_TIMEPLT

#include "timeplt.h"
#include "timeplt_rom.h"
#include "timeplt_snd_rom.h"
#include "timeplt_tilemap.h"
#include "timeplt_spritemap.h"

// two AY at 0x4000-0x7fff, 1 KB RAM mirrored over 0x3000-0x3fff, RC filter
// select at 0x8000-0xffff.
static const KonamiSound::Layout TIMEPLT_SOUND = {
  KonamiSound::BUS_MEMORY, 2, 0, {{0x00, 0x00}, {0x00, 0x00}},
  0x3000, 0x0400, 0x3fff, 0x8000, 0xffff, KonamiSound::IRQ_RISING,
  KonamiSound::TIMER_TIMEPLT, 1789772, 5
};

// Wait loops of the sound program for the next timer tick: port B is read
// by rst 08 (ld (5000),a; ld a,(4000); ret):
//   00c0: ld a,0f; rst 08; and f0; jr nz,00c0
// A pass takes 73 cycles, the read comes 31 cycles in.
static const KonamiSound::IdleLoops TIMEPLT_IDLE = {
  {0x00c0, 73, 31, 0xf0, KonamiSound::STAY_SET, 0},
};

static const uint16_t SOUND_ROM_SIZE = 0x1000;

timeplt::timeplt()
  : timeplt_rom(timeplt_rom_blob),
    timeplt_snd_rom(timeplt_snd_rom_blob),
    timeplt_spritemap(timeplt_spritemap_blob),
    timeplt_tilemap(timeplt_tilemap_blob),
    sound(TIMEPLT_SOUND, TIMEPLT_IDLE) { }

// Main CPU: 24 KB ROM, color RAM, work RAM. Video RAM is mapped for reads:
// its writes mark the boot. Sound CPU: 4 KB ROM, 1 KB RAM mirrored up to
// 0x3fff. Sprite RAM (256 bytes, mirrored within its page) and I/O stay
// with ioRead / ioWrite.
void timeplt::start(void) {
  maps[0].mapRead(0x0000, 0x5fff, timeplt_rom.data());
  maps[0].mapRead(0xa000, 0xafff, memory + MEM_COLORRAM);
  maps[0].mapWrite(0xa000, 0xa3ff, memory + MEM_COLORRAM);
  maps[0].mapWrite(0xa800, 0xafff, memory + MEM_WORKRAM);

  sound.attach(timeplt_snd_rom.data(), SOUND_ROM_SIZE, snd_ram);
  sound.mapMemory(maps[1]);
  selectCpu(0, maps[0]);

  // rule D7: no first unpack after the emulation task started
  timeplt_tilemap.data();
  timeplt_spritemap.data();
}

unsigned char timeplt::ioRead(unsigned short Addr) {
  if(current_cpu == 1) {
    return sound.rd(Addr);
  }

  // ---- Main CPU memory map ----
  // Sprite RAM bank 0: 0xB000-0xB3FF (mirrors 256 bytes)
  if((Addr & 0xFC00) == 0xB000)
    return memory[MEM_SPRITES0 + (Addr & 0xFF)];

  // Sprite RAM bank 1: 0xB400-0xB7FF (mirrors 256 bytes)
  if((Addr & 0xFC00) == 0xB400)
    return memory[MEM_SPRITES1 + (Addr & 0xFF)];

  // I/O reads
  if(Addr == 0xC000) {
    multiplexUsed = 1;
    return scanline_counter;
  }

  if(Addr == 0xC200)
    return TIMEPLT_DSW2 | (input->demoSoundsOff() ? TIMEPILOT_DSW2_DEMO_SOUND_OFF : TIMEPILOT_DSW2_DEMO_SOUND_ON);

  if(Addr == 0xC300) {
    // IN0: coins, start (active-LOW: 0xFF = idle, clear bit = pressed)
    unsigned char keymask = input->buttons_get();
    unsigned char retval = 0xFF;
    if(keymask & BUTTON_COIN)   retval &= ~0x01;  // coin 1
    if(keymask & BUTTON_START)  retval &= ~0x08;  // start 1
    return retval;
  }

  if(Addr == 0xC320) {
    // IN1: P1 joystick + fire (active-LOW)
    unsigned char keymask = input->buttons_get();
    unsigned char retval = 0xFF;
    if(keymask & BUTTON_LEFT)   retval &= ~0x01;
    if(keymask & BUTTON_RIGHT)  retval &= ~0x02;
    if(keymask & BUTTON_UP)     retval &= ~0x04;
    if(keymask & BUTTON_DOWN)   retval &= ~0x08;
    if(keymask & BUTTON_FIRE)   retval &= ~0x10;
    return retval;
  }

  if(Addr == 0xC340) {
    // IN2: P2 (active-LOW, idle)
    return 0xFF;
  }

  if(Addr == 0xC360)
    return TIMEPLT_DSW1;

  return 0x00;
}

void timeplt::ioWrite(unsigned short Addr, unsigned char Value) {
  if(current_cpu == 1) {
    sound.wr(Addr, Value);
    return;
  }

  // ---- Main CPU writes ----
  // Video RAM 0xA400-0xA7FF
  if(Addr >= 0xA400 && Addr <= 0xA7FF) {
    if(!game_started)
      game_started = 1;
    memory[MEM_VIDEORAM + (Addr & 0x03FF)] = Value;
    return;
  }

  // Sprite RAM bank 0: 0xB000-0xB3FF (mirrors 256 bytes)
  if((Addr & 0xFC00) == 0xB000) {
    memory[MEM_SPRITES0 + (Addr & 0xFF)] = Value;
    return;
  }

  // Sprite RAM bank 1: 0xB400-0xB7FF (mirrors 256 bytes)
  if((Addr & 0xFC00) == 0xB400) {
    memory[MEM_SPRITES1 + (Addr & 0xFF)] = Value;
    return;
  }

  // Sound latch 0xC000
  if(Addr == 0xC000) {
    sound.latch(Value);
    return;
  }

  // Watchdog 0xC200
  if(Addr == 0xC200)
    return;

  // LS259 latch at 0xC300-0xC30F (address bit 1-3 select output, data bit 0 = value)
  if(Addr >= 0xC300 && Addr <= 0xC30F) {
    unsigned char bit_sel = (Addr >> 1) & 0x07;
    unsigned char bit_val = Value & 1;
    switch(bit_sel) {
      case 0: nmi_enable = bit_val; break;           // Q0 = NMI enable
      case 1: break;                                 // Q1 = flip screen (ignored, always upright)
      case 2: sound.irq(bit_val); break;             // Q2 = sound CPU IRQ trigger
      case 3: break;                                 // Q3 = mute audio (ignore)
      case 4: video_enable = bit_val; break;         // Q4 = video enable
      case 5: break;                                 // Q5 = coin counter 1
      case 6: break;                                 // Q6 = coin counter 2
      case 7: break;                                 // Q7 = unused
    }
    return;
  }
}

// Time Pilot: Main Z80 @ 3.072 MHz + Sound Z80 @ 1.789 MHz + 2x AY-3-8910
void timeplt::run_frame(void) {
  multiplexUsed = 0;
  multiplexUsedCopy = 0;
  scanline_counter = 0;

  static const int PASSES = 1280;
  sound.beginFrame(PASSES);
  for(int i = 0; i < PASSES; i++) {
    selectCpu(0, maps[0]);
    StepZ80(&cpu[0]); StepZ80(&cpu[0]); StepZ80(&cpu[0]); StepZ80(&cpu[0]);

    selectCpu(1, maps[1]);
    sound.run(cpu[1]);

    if ((i % 5) == 0) scanline_counter++;

    if (multiplexUsed && !multiplexUsedCopy) {
      multiplexUsedCopy=1;
      memcpy(multiplex.bank0, &memory[MEM_SPRITES0], SPRITE_BYTES);
      memcpy(multiplex.bank1, &memory[MEM_SPRITES1], SPRITE_BYTES);
    }
  }
  sound.endFrame();

  vblank.publish([this](VideoState &v) {
    if (multiplexUsed)
      v.top = multiplex;
    else
      memset(&v.top, 0, sizeof(v.top));
    memcpy(v.bottom.bank0, &memory[MEM_SPRITES0], SPRITE_BYTES);
    memcpy(v.bottom.bank1, &memory[MEM_SPRITES1], SPRITE_BYTES);
    v.video_enable = video_enable;
  });

  // Main CPU: NMI at VBlank
  if(nmi_enable) {
    selectCpu(0, maps[0]);
    IntZ80(&cpu[0], INT_NMI);
  }
}

// Helper: extract sprites from a sprite RAM buffer pair into the sprite list.
// Sprites are cells turned to the ROT90 panel by romconv.
void timeplt::extract_sprites(const unsigned char *bank0, const unsigned char *bank1) {
  for(int offs = 0x3E; offs >= 0x10 && active_sprites < 128; offs -= 2) {
    struct sprite_S spr;

    unsigned char sx_raw = bank0[offs];           // landscape X position
    unsigned char sy_raw = bank1[offs + 1];       // landscape Y position
    unsigned char code   = bank0[offs + 1];       // sprite code
    unsigned char attr   = bank1[offs];            // color + flip

    unsigned char color = attr & 0x3F;          // 6-bit color
    unsigned char flipx = (~attr >> 6) & 1;     // bit6 inverted = flipX
    unsigned char flipy = (attr >> 7) & 1;      // bit7 = flipY

    // MAME: sy = 241 - spriteram2[offs+1]
    int sy = 241 - sy_raw;

    // Skip offscreen sprites
    if(sy <= -16 || sy >= 256) continue;

    // ROT90: native Y -> panel x, native X -> panel line
    spr.x = (int)sy_raw - 17;
    spr.y = (int)sx_raw + 16;

    spr.code = code;
    spr.color = color;

    // cells turned to the panel: native flipY mirrors panel columns,
    // native flipX panel rows
    spr.flags = (flipy ? FLIP_PIXELS : 0) | (flipx ? FLIP_ROWS : 0);

    if((spr.y > -16) && (spr.y < 304) && (spr.x > -16) && (spr.x < 224)) {
      sprite[active_sprites++] = spr;
    }
  }
}

void timeplt::prepare_frame(void) {
  active_sprites = 0;
  vblank.read(video);

  if(!video.video_enable) return;

  extract_sprites(video.top.bank0, video.top.bank1);
  extract_sprites(video.bottom.bank0, video.bottom.bank1);
}

static const int TIMEPLT_STRIP_W = 224;

// One tile of the given category (MAME: tileinfo.category = attr bit 4);
// false if the tile has the other one.
bool timeplt::drawTile(const blit::Strip &strip, char col, uint8_t category) {
  const unsigned short addr = tileaddr[strip.top >> 3][col];
  const unsigned char cram_val = memory[MEM_COLORRAM + addr];
  if(((cram_val >> 4) & 1) != category)
    return false;

  // code: videoram + bit5 of colorram * 256, color: 5 bits.
  // MAME TILE_FLIPYX(attr >> 6), ROT90 swaps the axes: native flipX (bit6)
  // mirrors panel rows, flipY (bit7) panel pixels (as the sprites).
  const uint8_t flip = ((cram_val & 0x40) ? FLIP_ROWS : 0) | ((cram_val & 0x80) ? FLIP_PIXELS : 0);
  const blit::Cells<uint16_t> tile = {
    timeplt_tilemap[memory[MEM_VIDEORAM + addr] + ((cram_val & 0x20) << 3)], 8, 8};
  blit::draw(strip, tile, 8 * col, strip.top, flip, timeplt_char_colormap[cram_val & 0x1F],
             blit::ALL);
  return true;
}

void timeplt::render_row(short row) {
  if(row <= 1 || row >= 34) return;

  if(!video.video_enable) return;

  // MAME render order: tiles(category 0) → sprites → tiles(category 1)
  // Category 1 tiles are drawn ON TOP of sprites (e.g. "© KONAMI 1982" text)
  const blit::Strip strip(frame_buffer, TIMEPLT_STRIP_W, 8 * row);

  // Pass 1: tiles with category 0 (under sprites), category 1 columns noted
  uint32_t cat1 = 0;
  for(char col = 0; col < 28; col++)
    if(!drawTile(strip, col, 0))
      cat1 |= 1u << col;

  // Pass 2: sprites
  for(unsigned char s = 0; s < active_sprites; s++) {
    const sprite_S &spr = sprite[s];
    if((spr.y < 8 * (row + 1)) && ((spr.y + 16) > 8 * row)) {
      const blit::Cells<uint16_t> cells = {timeplt_spritemap[spr.code], 16, 16};
      blit::draw(strip, cells, spr.x, spr.y, spr.flags, timeplt_sprite_colormap[spr.color],
                 blit::SKIP_PEN0);
    }
  }

  // Pass 3: tiles with category 1 (over sprites)
  for(char col = 0; cat1; col++, cat1 >>= 1)
    if(cat1 & 1)
      drawTile(strip, col, 1);
}

const Logo &timeplt::logo(void) {
  return timeplt_logo;
}

#ifdef LED_PIN
void timeplt::gameLeds(CRGB *leds) {
  static constexpr LedDotFx DOT = {33, LedPath::BOUNCE, LED_CYAN, LED_BLACK,
                                   {LED_WHITE, LED_WHITE, LED_WHITE, LED_WHITE,
                                    LED_WHITE, LED_WHITE, LED_WHITE}};
  ledDot(leds, led_state, DOT);
}

const CRGB timeplt::MENU_LEDS[NUM_LEDS] = {LED_CYAN, LED_WHITE, LED_CYAN, LED_WHITE, LED_CYAN, LED_WHITE, LED_CYAN};
#endif

#endif // GAME_TIMEPLT
