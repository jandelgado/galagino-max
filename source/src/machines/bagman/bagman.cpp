#include "../../catalog.h"
#ifdef GAME_BAGMAN

#include "bagman.h"
#include "bagman_rom.h"
#include "bagman_tilemap.h"
#include "bagman_spritemap.h"
#include "bagman_cmap.h"
#include "../../emulation/spriteflip.h"

static const int BAGMAN_STRIP_W = 224;
// MAME sprites_clip: the line buffer drops native x < 17, panel lines < 33
static const int BAGMAN_SPRITE_TOP = 33;

bagman::bagman()
  : bagman_rom_cpu(bagman_rom_cpu_blob),
    bagman_sprites(bagman_sprites_blob),
    bagman_tilemap(bagman_tilemap_blob) { }

// 24 KB ROM, 2 KB RAM, video RAM and sprite RAM (1 KB each): I/O is left
// for ioRead / ioWrite
void bagman::start(void) {
  static const uint16_t VIDEO_RAM = 0x0800, SPRITE_RAM = 0x0c00;  // in `memory`

  map.mapRead(0x0000, 0x5fff, bagman_rom_cpu.data());
  map.mapRead(0x6000, 0x67ff, memory);
  map.mapWrite(0x6000, 0x67ff, memory);
  map.mapRead(0x9000, 0x93ff, memory + VIDEO_RAM);
  map.mapWrite(0x9000, 0x93ff, memory + VIDEO_RAM);
  map.mapRead(0x9800, 0x9bff, memory + SPRITE_RAM);
  map.mapWrite(0x9800, 0x9bff, memory + SPRITE_RAM);
  selectCpu(0, map);

  // rule D7: no first unpack after the emulation task started
  bagman_tilemap.data();
  bagman_sprites.data();
}

unsigned char bagman::ioRead(unsigned short Addr) {
  // IN0
  if(Addr == 0xa000) {
    unsigned char keymask = input->buttons_get();
    unsigned char retval = 0x00;
    
    if(keymask & BUTTON_COIN)  retval |= 0x02;
    if(keymask & BUTTON_START) retval |= 0x04;
    if(keymask & BUTTON_LEFT)  retval |= 0x08;
    if(keymask & BUTTON_RIGHT) retval |= 0x10;
    if(keymask & BUTTON_UP)    retval |= 0x20;
    if(keymask & BUTTON_DOWN)  retval |= 0x40;
    if(keymask & BUTTON_FIRE)  retval |= 0x80;
      return retval;
  }

  // IN1
  if(Addr == 0xa800) return BAGMAN_DIP1;

  // IN2
  if(Addr == 0xb000) return BAGMAN_DIP2;

  // watchdog
  if(Addr == 0xb800) return 0x00;

  return 0xff;
}

void bagman::ioWrite(unsigned short Addr, unsigned char Value) {
  // coin_count_0_w
  if(Addr == 0xa003) return;

  // lfo_freq_w (not used)
  if((Addr >= 0xa004) && (Addr <= 0xa007)) return;

	// sound_w (not used)
  if((Addr >= 0xa800) && (Addr <= 0xa807)) return;

  // irq_enable_w
  if(Addr == 0xb001) {
    irq_enable[0] = Value & 1;
    return;
  }
    
  // gfxbank_w
  if (Addr == 0xb002) {
    gfxbank = Value;
    return;
  }

  // flip_screen_x_w
  if (Addr == 0xb006) return;

  // flip_screen_y_w
  if (Addr == 0xb007) return;
  
	// pitch_w
  if (Addr == 0xb800) {
    pitch_w(Value);
    return;
  }
}

void bagman::pitch_w(uint8_t data) {
  unsigned char duration = (data & 0xf0) >> 4;
  unsigned char sound = data & 0x0f;
  unsigned char pause = 0xf;

  // silence...
  if (data == 0xff) {
    duration = 0;
  }

  soundregs[0] = 0; // duration lowbyte
  soundregs[1] = duration; // duration highbyte
  soundregs[2] = sound;
  soundregs[3] = pause;
}

void bagman::run_frame(void) {
  for(int i=0;i<INST_PER_FRAME;i++) {
    StepZ80(&cpu[0]); StepZ80(&cpu[0]); StepZ80(&cpu[0]); StepZ80(&cpu[0]);
  }
  
  if(irq_enable[0]) {
    // wait till last interrupt acknowledged
    while (cpu[0].IFF != 0x0b) {
      StepZ80(&cpu[0]);
    }

    IntZ80(&cpu[0], INT_RST38);
  }
  
  if (!game_started)
    game_started = 1;
}

void bagman::prepare_frame(void) {
  active_sprites = 0;
  // bagman supports a total of 8 sprites of 8x8 size
  for(int idx=7;idx>=0 && active_sprites < 92;idx--) {
    // sprites are stored at 0x0c40
    unsigned char *sprite_base_ptr = memory + 0xc40 + 4*idx;
    struct sprite_S spr;     

    if(sprite_base_ptr[3]) {
      // MAME galaxian sprites_draw, ROT90: x = 224 - sy with sy = 240 -
      // byte 0, the first three sprites one line earlier; y = 16 + sx with
      // sx = byte 3 + 1
      spr.x = sprite_base_ptr[0] - 16 - (idx < 3);
      spr.y = sprite_base_ptr[3] + 17;
      spr.color = sprite_base_ptr[2] & 7;
      spr.code = sprite_base_ptr[1] & 0x3f;
      spr.code |= ((gfxbank << 7) | 0x40);
      spr.code &= 0x7F; //0...127
      // MAME flipy (bit 7) mirrors the panel row, flipx (bit 6) the rows
      spr.flags = ((sprite_base_ptr[1] & 0x80) ? FLIP_PIXELS : FLIP_NONE) |
                  ((sprite_base_ptr[1] & 0x40) ? FLIP_ROWS : FLIP_NONE);
      if((spr.y > -16) && (spr.y < 288) && (spr.x > -16) && (spr.x < 224))
      	sprite[active_sprites++] = spr;
    }    
  }
}

// Tiles with pen 0 clear over the black strip, then the 16x16 sprites
// (flipped at draw time) on top. Rows 0, 1, 34 and 35 stay black.
void bagman::render_row(short row) {
  if(row <= 1 || row >= 34) return;

  const blit::Strip strip(frame_buffer, BAGMAN_STRIP_W, 8 * row);

  for(int col = 0; col < 28; col++) {
    unsigned short addr = tileaddr[row][col];
    unsigned short chr = memory[0x0800 + addr] | (gfxbank << 9);

    // bagman has a very reduced color handling
    const unsigned short *colors = bagman_colormap[memory[0xc00 + 2 * (addr & 31) + 1] & 7];
    const blit::Cells<uint16_t> tile = { bagman_tilemap[chr], 8, 8 };
    blit::rows(strip, tile, 8 * col, 0, 0, blit::LINES, FLIP_NONE, colors, blit::SKIP_PEN0);
  }

  const int top = strip.top > BAGMAN_SPRITE_TOP ? strip.top : BAGMAN_SPRITE_TOP;
  const int bottom = strip.top + blit::LINES;
  for(unsigned char s = 0; s < active_sprites; s++) {
    const sprite_S &spr = sprite[s];
    const int first = spr.y > top ? spr.y : top;
    const int last = spr.y + 16 < bottom ? spr.y + 16 : bottom;
    if(first >= last) continue;

    const blit::Cells<uint16_t> e = { (const uint16_t *)bagman_sprites[spr.code], 16, 16 };
    blit::rows(strip, e, spr.x, first - strip.top, first - spr.y, last - first, spr.flags,
               bagman_colormap[spr.color], blit::SKIP_PEN0);
  }
}

const Logo &bagman::logo(void) {
  return bagman_logo;
}

#ifdef LED_PIN
void bagman::gameLeds(CRGB *leds) {
  static char sub_cnt = 0;
  if(sub_cnt++ == 24) {
    sub_cnt = 0;
    static char pos = 0;
    for(char c = 0; c < NUM_LEDS; c++) {
      if(c == pos) {
        leds[c] = LED_YELLOW;
      } else {
        leds[c] = ((c + pos) % 3 == 0) ? LED_RED : LED_BLACK;
      }
    }
    pos = (pos + 1) % NUM_LEDS;
  }
}

const CRGB bagman::MENU_LEDS[NUM_LEDS] = {LED_YELLOW, LED_RED, LED_BLACK, LED_YELLOW, LED_BLACK, LED_RED, LED_YELLOW};
#endif

#endif // GAME_BAGMAN
