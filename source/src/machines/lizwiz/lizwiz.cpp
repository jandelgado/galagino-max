#include "../../catalog.h"
#ifdef GAME_LIZWIZ

#include "lizwiz.h"
#include "lizwiz_rom.h"
#include "lizwiz_tilemap.h"
#include "lizwiz_spritemap.h"
#include "lizwiz_cmap.h"

lizwiz::lizwiz()
  : lizwiz_rom(lizwiz_rom_blob),
    lizwiz_sprites(lizwiz_sprites_blob),
    lizwiz_tilemap(lizwiz_tilemap_blob) { }

void lizwiz::start(void) {
  const unsigned char *rom = lizwiz_rom.data();

  // 16 KB ROM at 0x0000, 8 KB more at 0x8000, RAM at 0x4000. Writes ignore
  // a15 (RAM again at 0xc000), reads do not.
  map.mapRead(0x0000, 0x3fff, rom);
  map.mapRead(0x8000, 0x9fff, rom + 0x4000);
  map.mapRead(0x4000, 0x4fff, memory);
  map.mapWrite(0x4000, 0x4fff, memory);
  map.mapWrite(0xc000, 0xcfff, memory);
  selectCpu(0, map);
}

// 0x5000: inputs and DIP switch (RAM and ROM: see the map in start())
unsigned char lizwiz::ioRead(unsigned short Addr) {
  if((Addr & 0xf000) == 0x5000) {
    // get a mask of currently pressed keys
    unsigned char keymask = input->buttons_get();
    
    if(Addr == 0x5080)    // dip switch
      return LIZWIZ_DIP;
    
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
      if(keymask & BUTTON_FIRE)  retval &= ~0x10;  
      return retval;
    }
  }
  return 0xff;
}

void lizwiz::ioWrite(unsigned short Addr, unsigned char Value) {
  Addr &= 0x7fff;   // a15 is unused

  if((Addr & 0xff00) == 0x5000) {
    // 0x5060 to 0x506f writes through to ram (spriteram2)
    if((Addr & 0xfff0) == 0x5060)
      memory[Addr - 0x4000] = Value;
    
    if(Addr == 0x5000) 
      irq_enable[0] = Value & 1;
    
    if((Addr & 0xffe0) == 0x5040) {
      if(soundregs[Addr - 0x5040] != Value & 0x0f)
	      soundregs[Addr - 0x5040] = Value & 0x0f;
    }    
    return;
  }
} 

void lizwiz::outZ80(unsigned short Port, unsigned char Value) {
  irq_ptr = Value;
}

void lizwiz::run_frame(void) {
  for(int i=0;i<INST_PER_FRAME;i++) {
    StepZ80(cpu); StepZ80(cpu); StepZ80(cpu); StepZ80(cpu);
  }
      
  if(irq_enable[0])
    IntZ80(cpu, irq_ptr);     

  // "P" of PLAYER 1 in the top left corner: the game has booted
  if (!game_started && memory[970] == 80)
    game_started = 1;
}

const unsigned short *lizwiz::tileRom(unsigned short addr) {
  return lizwiz_tilemap[memory[addr]];
}

const unsigned short *lizwiz::colorRom(unsigned short addr) {
  return lizwiz_colormap[addr];
}

const uint32_t *lizwiz::spriteRom(unsigned char code) {
  return lizwiz_sprites[code];
}

const Logo &lizwiz::logo(void) {
  return lizwiz_logo;
}

#ifdef LED_PIN
void lizwiz::menuLeds(CRGB *leds) {
  static const CRGB menu_leds[7] = {LED_GREEN, LED_MAGENTA, LED_GREEN, LED_WHITE, LED_GREEN, LED_MAGENTA, LED_GREEN};
  memcpy(leds, menu_leds, NUM_LEDS * sizeof(CRGB));
}

void lizwiz::gameLeds(CRGB *leds) {
  static char sub_cnt = 0;
  if(sub_cnt++ == 16) {
    sub_cnt = 0;
    static char pos = 0;
    for(char c = 0; c < NUM_LEDS; c++) {
      if(c == pos) leds[c] = LED_MAGENTA;
      else         leds[c] = LED_GREEN;
    }
    pos = (pos + 1) % NUM_LEDS;
  }
}
#endif

#endif // GAME_LIZWIZ
