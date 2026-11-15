#include "../../catalog.h"
#ifdef GAME_ANTEATER

#include "anteater.h"
#include "anteater_rom1.h"
#include "anteater_rom2.h"
#include "anteater_tilemap.h"
#include "anteater_spritemap.h"
#include "anteater_cmap.h"
#include "../../emulation/blit.h"

// render strip width (renderWidth())
static const int16_t ANTEATER_STRIP_W = 224;

anteater::anteater()
  : anteater_rom_cpu1(anteater_rom_cpu1_blob),
    anteater_rom_cpu2(anteater_rom_cpu2_blob),
    anteater_sprites(anteater_sprites_blob),
    anteater_tilemap(anteater_tilemap_blob) { }

void anteater::reset() {
  machineBase::reset();
  ignoreFireButton = 1;
  game_started = 1;
}

void anteater::start(void) {
  // 16 KB main ROM, main RAM and tile RAM (contiguous in `memory`), 4 KB
  // audio ROM, the audio CPU's RAM at 0x8000
  maps[0].mapRead(0x0000, 0x3fff, anteater_rom_cpu1.data());
  maps[0].mapRead(0x8000, 0x8bff, memory);
  maps[0].mapWrite(0x8000, 0x8bff, memory);
  maps[1].mapRead(0x0000, 0x0fff, anteater_rom_cpu2.data());
  maps[1].mapRead(0x8000, 0x8fff, memory + AUDIO_RAM_OFFSET);
  maps[1].mapWrite(0x8000, 0x8fff, memory + AUDIO_RAM_OFFSET);
  selectCpu(0, maps[0]);

  // rule D7: no first unpack after the emulation task started
  anteater_tilemap.data();
  anteater_sprites.data();
}

// main CPU: I/O; the audio CPU has nothing to read outside its map
unsigned char anteater::ioRead(unsigned short Addr) {
  if(current_cpu == 0) {
    // 0x9800 - 0x9803 - PPI8255 0 
    if((Addr >= 0x9800) && (Addr <= 0x9803)) {
      unsigned char keymask = input->buttons_get();
      unsigned char retval = 0xff;
    
      if(Addr == 0x9800) {
	      if(keymask & BUTTON_COIN)  retval &= ~0x40;
	      if(keymask & BUTTON_LEFT)  retval &= ~0x20;
	      if(keymask & BUTTON_RIGHT) retval &= ~0x10;
	      if(keymask & BUTTON_DOWN)  retval &= ~0x08;
	      if(keymask & BUTTON_UP)    retval &= ~0x04;
	      
        // if game started with fire button, do not jump to service mode...
        if (ignoreFireButton & !(keymask & BUTTON_FIRE))
          ignoreFireButton = 0;

        if(!ignoreFireButton && (keymask & BUTTON_FIRE)) {
          retval &= ~0x01;
        }
      }
      
      if(Addr == 0x9801) {
	      return ANTEATER_DIP1 | (input->demoSoundsOff() ? ANTEATER_DIP_DEMOSOUNDS_OFF : ANTEATER_DIP_DEMOSOUNDS_ON);
      }
      
      if(Addr == 0x9802) {
	      retval = ANTEATER_DIP2;
        if(keymask & BUTTON_START) 
          retval += 0x00;
        else
          retval += 0x01;
        
        return retval;
      }

      if(Addr == 0x9803) {
        return 0xff;
      }
      return retval;
    }
    
    // PPI8255 1 not used...
    if((Addr >= 0xa000) & (Addr <= 0xa003))
      return 0x00;
 
    // watchdog
    if(Addr == 0xb000)
      return 0x00;
  }
  return 0xff;
}

void anteater::ioWrite(unsigned short Addr, unsigned char Value) {
  if(current_cpu == 0) {
    // sprite ram
    if((Addr >= 0x9000) & (Addr <= 0x90ff)) {
      memory[Addr - 0x9000 + 0x0c00] = Value;   // map to 0x0c00
      return;
    }

    // PPI8255 0 not used: 0x9803: 0x9b
    if((Addr >= 0x9800) & (Addr <= 0x9803)) {
      return;
    }

    // PPI8255 1
    if((Addr >= 0xa000) & (Addr <= 0xa003)) {
      // PA goes to AY port A and can be read by SND CPU through the AY
      if(Addr == 0xa000) {
        snd_command = Value;
      }
	      
      // rising edge on bit 3 sets audio irq
      if(Addr == 0xa001) {
	      snd_irq_state = Value & 8;
      }
	    return;
    }

    if(Addr == 0xa801) {  
      irq_enable[0] = Value & 1;
      return;
    }

    if(Addr == 0xa803) {
      showCustomBackground = Value & 1;
      return;
    } 
  } 
  else {
    //konami_sound_filter
    if((Addr & 0xf000) == 0x9000) {
    }
  }
}

// called by audio cpu only...
void anteater::outZ80(unsigned short Port, unsigned char Value) {
  // AY8910 2 address
  if((Port & 0xff) == 0x10) {
    snd_ay_port = Value & 15;
    return;
  } 

  // AY8910 2 value
  if((Port & 0xff) == 0x20) {
    soundregs[16 + snd_ay_port] = Value; 
    return;
  }

  // AY8910 1 address
  if((Port & 0xff) == 0x40) {
    snd_ay_port = Value & 15;
    return;
  }

  // AY8910 1 value
  if((Port & 0xff) == 0x80) {
    soundregs[snd_ay_port] = Value;      
    return;
  }
}

// called by audio cpu only...
unsigned char anteater::inZ80(unsigned short Port) {     
  // AY8910 2
  if((Port & 0xff) == 0x20) {
    if(snd_ay_port < 14)
      return soundregs[16 + snd_ay_port];
  }

  // AY8910 1
  if((Port & 0xff) == 0x80) {
    if(snd_ay_port < 14)
      return soundregs[snd_ay_port];

    // command register Port A
    if(snd_ay_port == 14)
      return snd_command;    
  }
  return 0x0;
}

void anteater::run_frame(void) {
  for(int i=0;i<INST_PER_FRAME;i++) {
    selectCpu(0, maps[0]); StepZ80(&cpu[0]); StepZ80(&cpu[0]); StepZ80(&cpu[0]); StepZ80(&cpu[0]);
    selectCpu(1, maps[1]); StepZ80(&cpu[1]); StepZ80(&cpu[1]);
    
    if(snd_irq_state) {
      snd_irq_state = 0;
      IntZ80(&cpu[1], INT_RST38);
    } 
  }

  if(irq_enable[0]) {
    selectCpu(0, maps[0]);
    IntZ80(&cpu[0], INT_NMI);
  }
}

void anteater::prepare_frame(void) {
  active_sprites = 0;
  for(int idx=7;idx>=0 && active_sprites < 92;idx--) {
    // sprites are stored at 0x0c40
    unsigned char *sprite_base_ptr = memory + 0xc40 + 4*idx;
    struct sprite_S spr;     

    if(sprite_base_ptr[3]) {
      spr.x = sprite_base_ptr[0] - 16;
      spr.y = sprite_base_ptr[3] + 17;
      spr.color = sprite_base_ptr[2] & 7; 
      spr.code = sprite_base_ptr[1] & 0x3f;
      spr.flags =   ((sprite_base_ptr[1] & 0x80)?2:0);

      if((spr.y > -16) && (spr.y < 288) && (spr.x > -16) && (spr.x < 224))
      	sprite[active_sprites++] = spr;
    }    
  }
}

// draw a single 8x8 tile
void anteater::blit_tile(short row, char col) {
  if((row < 2) || (row >= 34))
    return;

  unsigned short addr = tileaddr[row][col];
  const blit::Strip strip = {frame_buffer, ANTEATER_STRIP_W, (int16_t)(8 * row)};
  const blit::Cells<uint16_t> tile = {tileRom(memory[0x0800 + addr]), 8, 8};
  blit::draw(strip, tile, 8 * col, 8 * row, FLIP_NONE, tileColors(addr), blit::SKIP_PEN0);
}

// anteater can scroll single lines. col -1 is the tile entering at the left
// edge; the strip clips both edges.
void anteater::blit_tile_scroll(short row, signed char col, short scroll) {
  if((row < 2) || (row >= 34))
    return;

  // one tile (8 pixels) further is an address offset of 32
  const unsigned short first = col >= 0 ? tileaddr[row][col] : tileaddr[row][0] + 32;
  const unsigned short addr = (first + ((scroll & ~7) << 2)) & 1023;

  const blit::Strip strip = {frame_buffer, ANTEATER_STRIP_W, (int16_t)(8 * row)};
  const blit::Cells<uint16_t> tile = {tileRom(memory[0x0800 + addr]), 8, 8};
  blit::draw(strip, tile, 8 * col + (scroll & 7), 8 * row, FLIP_NONE, tileColors(addr),
             blit::SKIP_PEN0);
}

// anteater has a very reduced color handling
const unsigned short *anteater::tileColors(unsigned short addr) {
  const int c = memory[0xc00 + 2 * (addr & 31) + 1] & 7;
  return colorRom(c);
}

void anteater::blit_sprite(short row, unsigned char s) {
  const blit::Strip strip = {frame_buffer, ANTEATER_STRIP_W, (int16_t)(8 * row)};
  const blit::Cells<uint16_t> spr = {(const uint16_t *)spriteRom(sprite[s].code), 16, 16};
  blit::draw(strip, spr, sprite[s].x, sprite[s].y, sprite[s].flags & 3, colorRom(sprite[s].color),
             blit::SKIP_PEN0);
}

void anteater::render_row(short row) {
  // don't render lines 0, 1, 34 and 35
  if(row <= 1 || row >= 34) return;

  if (showCustomBackground && row >=2 && row <= 33)
    memset(frame_buffer, 8, 2 * 224 * 8);

  // get scroll info for this row
  unsigned char scroll = memory[0xc00 + 2 * (row - 2)];
  //scroll = ((scroll << 4) & 0xf0) | ((scroll >> 4) & 0x0f);
  
  // render 28 tile columns per row. Handle anteater specific
  // scroll capabilities
  if(scroll == 0) // no scroll in this line?
    for(char col=0;col<28;col++)
      blit_tile(row, col);
  else {
    // if scroll offset is multiple of 8, then
    // 28 tiles are sufficient, otherwise the first
    // fragment needs to be drawn
    if(scroll & 7) 
      blit_tile_scroll(row, -1, scroll);
    
    for(char col=0;col<28;col++)
      blit_tile_scroll(row, col, scroll);
  }
  // render sprites
  for(unsigned char s=0;s<active_sprites;s++) {
    // check if sprite is visible on this row
    if((sprite[s].y < 8*(row+1)) && ((sprite[s].y+16) > 8*row))
      blit_sprite(row, s);
  }
}

const unsigned short *anteater::tileRom(unsigned short addr) {
  return anteater_tilemap[addr];
}

const unsigned short *anteater::colorRom(unsigned short addr) {
  return anteater_colormap[addr];
}

const uint32_t *anteater::spriteRom(unsigned char code) {
  return anteater_sprites[code];
}

const Logo &anteater::logo(void) {
  return anteater_logo;
}

#ifdef LED_PIN
void anteater::gameLeds(CRGB *leds) {
  static char sub_cnt = 0;
  if(sub_cnt++ == 20) {
    sub_cnt = 0;
    static char length = 1;
    static char extending = 1; 
    for(char c=0;c<NUM_LEDS;c++) {
      if(c < length) {
        leds[c] = LED_RED;
      } else {
        leds[c] = (c % 2 == 0) ? LED_YELLOW : LED_BLACK;
      }
    }
    if(extending) {
      length++;
      if(length == NUM_LEDS) {
        extending = 0;
      }
    } else {
      length--;
      if(length == 1) {
        extending = 1;
      }
    }
  }    
}

const CRGB anteater::MENU_LEDS[NUM_LEDS] = {LED_YELLOW, LED_BLACK, LED_RED, LED_BLACK, LED_RED, LED_BLACK, LED_YELLOW};
#endif

#endif // GAME_ANTEATER
