#include "../../catalog.h"
#ifdef GAME_ANTEATER

#include "anteater.h"
#include "anteater_rom1.h"
#include "anteater_rom2.h"
#include "anteater_tilemap.h"
#include "anteater_spritemap.h"
#include "anteater_cmap.h"

// scramble style board: AY 0 (latch, timer) at I/O 0x40 / 0x80, AY 1 at
// 0x10 / 0x20; RC filter select at 0x9000; 1 KB RAM mirrored over
// 0x8000-0x8fff; IRQ on the falling edge of bit 3 of
// PPI1 port B
static const KonamiSound::Layout ANTEATER_SOUND = {
  KonamiSound::BUS_IO, 2, 0, {{0x40, 0x80}, {0x10, 0x20}},
  0x8000, 0x0400, 0x8fff, 0x9000, 0x9fff, KonamiSound::IRQ_FALLING,
  KonamiSound::TIMER_GALAXIAN, 9, 5
};

// The sound program waits for its IRQ handler to set the word at 0x8101:
//   0cfe: ld bc,(8101); ld a,b; or c; jp nz,0b34; jr 0cfe
// A pass takes 50 cycles.
static const KonamiSound::IdleLoops ANTEATER_IDLE = {
  {0x0cfe, 50, 0, 0, KonamiSound::STAY_ZERO, 0x8101},
};

static const uint16_t ANTEATER_SOUND_ROM = 0x1000;

anteater::anteater()
  : frogger(ANTEATER_SOUND, ANTEATER_IDLE),
    anteater_rom_cpu1(anteater_rom_cpu1_blob),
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
  sound.attach(anteater_rom_cpu2.data(), ANTEATER_SOUND_ROM, memory + AUDIO_RAM_OFFSET);
  sound.mapMemory(maps[1]);
  selectCpu(0, maps[0]);

  // rule D7: no first unpack after the emulation task started
  setBoard({anteater_tilemap.data(), anteater_sprites.data(), anteater_colormap, memory + 0x0800,
            memory + 0x0c00, COLOR_DIRECT, SCROLL_PLAIN});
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
        sound.latch(Value);
      }

      // bit 3: audio IRQ
      if(Addr == 0xa001) {
        sound.irq(Value & 8);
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
    // RC filter select
    sound.wr(Addr, Value);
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

void anteater::render_row(short row) {
  // don't render lines 0, 1, 34 and 35
  if(row <= 1 || row >= 34) return;

  if (showCustomBackground && row >=2 && row <= 33)
    memset(frame_buffer, 8, 2 * 224 * 8);

  drawTiles(row);
  drawSprites(row);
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
