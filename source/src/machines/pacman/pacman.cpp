#include "../../catalog.h"
#if defined(GAME_ALIBABA) || defined(GAME_CRUSH) || defined(GAME_EYES) || defined(GAME_LIZWIZ) || \
    defined(GAME_MRTNT) || defined(GAME_MSPACMAN) || defined(GAME_PACMAN) || defined(GAME_PENGO) || \
    defined(GAME_THEGLOB)

#include "pacman.h"
#include "pacman_logo.h"
#include "pacman_rom.h"
#include "pacman_tilemap.h"
#include "pacman_spritemap.h"
#include "pacman_cmap.h"
#include "pacman_wavetable.h"
#include "../../emulation/spriteflip.h"

pacman::pacman()
  : pacman_rom(pacman_rom_blob),
    pacman_sprites(pacman_sprites_blob),
    pacman_tilemap(pacman_tilemap_blob) { }

void pacman::start(void) {
  rom_ptr = pacman_rom.data();
  mapBoard(rom_ptr);

  // rule D7: no first unpack after the emulation task started
  tileRom(0);
  spriteRom(0);
}

// The board's plain memory: 16 KB ROM at 0x0000, RAM at 0x4000. a15 is
// unused, so both appear again at +0x8000. 0x5000 (I/O) stays unmapped.
void pacman::mapBoard(const unsigned char *rom) {
  map.mapRead(0x0000, 0x3fff, rom);
  map.mapRead(0x8000, 0xbfff, rom);
  map.mapRead(0x4000, 0x4fff, memory);
  map.mapRead(0xc000, 0xcfff, memory);
  map.mapWrite(0x4000, 0x4fff, memory);
  map.mapWrite(0xc000, 0xcfff, memory);
  selectCpu(0, map);
}

// 0x5000: inputs and DIP switch (RAM and ROM: mapBoard())
unsigned char pacman::ioRead(unsigned short Addr) {
  Addr &= 0x7fff;   // a15 is unused

  if((Addr & 0xf000) == 0x5000) {
    // get a mask of currently pressed keys    
    unsigned char keymask = input->buttons_get();
    
    if(Addr == 0x5080)    // dip switch
      return PACMAN_DIP;
    
    if(Addr == 0x5000) {
      unsigned char retval = 0xff;
      if(keymask & BUTTON_UP)    retval &= ~0x01;
      if(keymask & BUTTON_LEFT)  retval &= ~0x02;
      if(keymask & BUTTON_RIGHT) retval &= ~0x04;
      if(keymask & BUTTON_DOWN)  retval &= ~0x08;
      if(keymask & BUTTON_COIN)  retval &= ~0x20;  
      return retval;
    }
    
    if(Addr == 0x5040) {
      unsigned char retval = 0xff; // 0xef for service
      if(keymask & BUTTON_START)  retval &= ~0x20;  
      return retval;
    }
  }
  return 0xff;
}

void pacman::ioWrite(unsigned short Addr, unsigned char Value) {
  Addr &= 0x7fff;   // a15 is unused

  if((Addr & 0xff00) == 0x5000) {
    // 0x5060 to 0x506f writes through to ram (spriteram2)
    if((Addr & 0xfff0) == 0x5060)
      memory[Addr - 0x4000] = Value;
    
    if(Addr == 0x5000) 
      irq_enable[0] = Value & 1;
    
    if((Addr & 0xffe0) == 0x5040) {
      if(soundregs[Addr - 0x5040] != (Value & 0x0f))
	      soundregs[Addr - 0x5040] = Value & 0x0f;
    }    
    return;
  }
} 

void pacman::outZ80(unsigned short Port, unsigned char Value) {
  irq_ptr = Value;
}

void pacman::run_frame(void) {
  for(int i=0;i<INST_PER_FRAME;i++) {
    StepZ80(cpu); StepZ80(cpu); StepZ80(cpu); StepZ80(cpu);
  }
      
  if(irq_enable[0])
    IntZ80(cpu, irq_ptr);     

  // "U" of 1UP in the top left corner: the game has booted
  if (!game_started && memory[985] == 85)
    game_started = 1;
}

void pacman::prepare_frame(void) {
  // Do all the preparations to render a screen.
  /* preprocess sprites */
  active_sprites = 0;
  for(int idx=0;idx<8 && active_sprites<92;idx++) {
    unsigned char *sprite_base_ptr = memory + 2*(7-idx);
    struct sprite_S spr;     
      
    spr.code = sprite_base_ptr[0x0ff0] >> 2;
    spr.color = sprite_base_ptr[0x0ff1] & 63;
    spr.flags = sprite_base_ptr[0x0ff0] & 3;
    
    // adjust sprite position on screen for upright screen
    spr.x = 255 - 16 - sprite_base_ptr[0x1060];
    spr.y = 16 + 256 - sprite_base_ptr[0x1061];

    if((spr.code < 64) &&
       (spr.y > -16) && (spr.y < 288) &&
       (spr.x > -16) && (spr.x < 224)) {      
      
      // save sprite in list of active sprites
      sprite[active_sprites++] = spr;
    }
  }
}

// draw a single 8x8 tile
void pacman::blit_tile(short row, char col) {
  unsigned short addr = tileaddr[row][col];
  const unsigned short *tile = tileRom(addr);
  const unsigned short *colors = colorRom(memory[0x400 + addr] & 63);
  unsigned short *ptr = frame_buffer + 8 * col;

  // 8 pixel rows per tile
  for(char r=0;r<8;r++,ptr+=(224-8)) {
    unsigned short pix = *tile++;
    // 8 pixel columns per tile
    for(char c=0;c<8;c++,pix>>=2) {
      if(pix & 3) *ptr = colors[pix&3];
      ptr++;
    }
  }
}

void pacman::blit_sprite(short row, unsigned char s) {
  SpriteRows2bpp spr(spriteRom(sprite[s].code), sprite[s].flags & 3);
  const unsigned short *colors = colorRom(sprite[s].color & 63);

  // create mask for sprites that clip left or right
  unsigned long mask = 0xffffffff;
  if(sprite[s].x < 0)      mask <<= -2*sprite[s].x;
  if(sprite[s].x > 224-16) mask >>= (2*(sprite[s].x-(224-16)));		

  short y_offset = sprite[s].y - 8*row;

  // check if there are less than 8 lines to be drawn in this row
  unsigned char lines2draw = 8;
  if(y_offset < -8) lines2draw = 16+y_offset;

  // check which sprite line to begin with
  unsigned short startline = 0;
  if(y_offset > 0) {
    startline = y_offset;
    lines2draw = 8 - y_offset;
  }

  // if we are not starting to draw with the first line, then
  // skip into the sprite image
  if(y_offset < 0)
    spr.skip(-y_offset);  

  // calculate pixel lines to paint  
  unsigned short *ptr = frame_buffer + sprite[s].x + 224*startline;
  
  // 16 pixel rows per sprite
  for(char r=0;r<lines2draw;r++,ptr+=(224-16)) {
    unsigned long pix = spr.next() & mask;
    // 16 pixel columns per tile
    for(char c=0;c<16;c++,pix>>=2) {
      unsigned short col = colors[pix&3];
      if(col) *ptr = col;
      ptr++;
    }
  }
}

void pacman::render_row(short row) {
  // render 28 tile columns per row
  for(char col=0;col<28;col++)
    blit_tile(row, col);
  
  // render sprites
  for(unsigned char s=0;s<active_sprites;s++) {
    // check if sprite is visible on this row
    if((sprite[s].y < 8*(row+1)) && ((sprite[s].y+16) > 8*row))
      blit_sprite(row, s);
  }
}

const unsigned short *pacman::tileRom(unsigned short addr) {
  return pacman_tilemap[memory[addr]];
}

const unsigned short *pacman::colorRom(unsigned short addr) {
  return pacman_colormap[addr];
}

const uint32_t *pacman::spriteRom(unsigned char code) {
  return pacman_sprites[code];
}

const NamcoWave *pacman::waveTable() {
  return pacman_wavetable;
}

const Logo &pacman::logo(void) {
  return pacman_logo;
}

#ifdef LED_PIN
void pacman::gameLeds(CRGB *leds) {
  // pacman: yellow on blue "knight rider" ...
  static char sub_cnt = 0;
  if(sub_cnt++ == 4) {
    sub_cnt = 0;
      
    // and also do the marquee LEDs
    static char led = 0;
      
    char il = (led<NUM_LEDS)?led:((2*NUM_LEDS-2)-led);
    for(char c=0;c<NUM_LEDS;c++) {
      if(c == il) leds[c] = LED_YELLOW;
      else        leds[c] = LED_BLUE;
    }
    led = (led + 1) % (2*NUM_LEDS-2);      
  }    
}

void pacman::menuLeds(CRGB *leds) {
  static const CRGB menu_leds[7] = {LED_BLUE, LED_BLACK, LED_YELLOW, LED_YELLOW, LED_YELLOW, LED_BLACK, LED_BLUE};
  memcpy(leds, menu_leds, NUM_LEDS*sizeof(CRGB));
}
#endif

#endif // pacman games
