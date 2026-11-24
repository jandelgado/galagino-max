#include "../../catalog.h"
#if defined(GAME_ALIBABA) || defined(GAME_CRUSH) || defined(GAME_EYES) || defined(GAME_LIZWIZ) || \
    defined(GAME_MRTNT) || defined(GAME_MSPACMAN) || defined(GAME_PACMAN) || defined(GAME_PENGO) || \
    defined(GAME_THEGLOB)

#include "pacman.h"
#include "../../emulation/blit.h"

// render strip width (renderWidth())
static const int16_t PACMAN_STRIP_W = 224;
#include "pacman_logo.h"
#include "pacman_rom.h"
#include "pacman_tilemap.h"
#include "pacman_spritemap.h"
#include "pacman_cmap.h"
#include "pacman_wavetable.h"

pacman::pacman()
  : pacman_rom(pacman_rom_blob),
    pacman_sprites(pacman_sprites_blob),
    pacman_tilemap(pacman_tilemap_blob) { }

void pacman::start(void) {
  mapBoard(pacman_rom.data());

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
    
    // adjust sprite position on screen for upright screen; sprites 0-2
    // one pixel left (MAME m_xoffsethack)
    spr.x = 255 - 16 - sprite_base_ptr[0x1060] - (7 - idx < 3);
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
  const blit::Strip strip = {frame_buffer, PACMAN_STRIP_W, (int16_t)(8 * row)};
  const blit::Cells<uint16_t> tile = {tileRom(addr), 8, 8};
  const unsigned short *colors = colorRom(memory[0x400 + addr] & 63);

  // opaque as MAME: pen 0 is not black in some games (lizwiz)
  blit::draw(strip, tile, 8 * col, 8 * row, FLIP_NONE, colors, blit::ALL);
}

void pacman::blit_sprite(short row, unsigned char s, short y) {
  const blit::Strip strip = {frame_buffer, PACMAN_STRIP_W, (int16_t)(8 * row)};
  // uint32_t[16] rows of 16 pixels = the same bytes as 2bpp cells
  const blit::Cells<uint16_t> spr = {(const uint16_t *)spriteRom(sprite[s].code), 16, 16};
  const unsigned short *colors = colorRom(sprite[s].color & 63);

  // black is transparent
  blit::draw(strip, spr, sprite[s].x, y, sprite[s].flags & 3, colors,
             blit::opaqueByColor(colors, 4));
}

void pacman::render_row(short row) {
  // render 28 tile columns per row
  for(char col=0;col<28;col++)
    blit_tile(row, col);
  
  // MAME clips the sprites to native x 16-271 = rows 2-33 and draws each
  // one again 256 lines up (wraparound, Crush Roller's tunnel)
  if (row < 2 || row >= 34) {
    return;
  }
  for (unsigned char s = 0; s < active_sprites; s++) {
    for (short y = sprite[s].y; y > 8 * row - 16; y -= 256) {
      if (y < 8 * (row + 1)) {
        blit_sprite(row, s, y);
      }
    }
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
    // and also do the marquee LEDs
  static constexpr LedDotFx DOT = {5, LedPath::BOUNCE, LED_YELLOW, LED_BLACK,
                                   {LED_BLUE, LED_BLUE, LED_BLUE, LED_BLUE,
                                    LED_BLUE, LED_BLUE, LED_BLUE}};
  ledDot(leds, led_state, DOT);
}

const CRGB pacman::MENU_LEDS[NUM_LEDS] = {LED_BLUE, LED_BLACK, LED_YELLOW, LED_YELLOW, LED_YELLOW, LED_BLACK, LED_BLUE};
#endif

#endif // pacman games
