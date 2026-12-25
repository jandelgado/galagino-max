#include "../../catalog.h"
#ifdef GAME_1942

#include "1942.h"

// Unpack eagerly. Blocks come from romconv (<game>_arena_plan.h): any order fits.
_1942::_1942()
  : _1942_charmap(_1942_charmap_blob),
    _1942_rom_cpu1(_1942_rom_cpu1_blob),
    _1942_rom_cpu1_b0(_1942_rom_cpu1_b0_blob),
    _1942_rom_cpu1_b1(_1942_rom_cpu1_b1_blob),
    _1942_rom_cpu1_b2(_1942_rom_cpu1_b2_blob),
    _1942_rom_cpu2(_1942_rom_cpu2_blob),
    _1942_sprites(_1942_sprites_blob),
    _1942_colormap_tiles(_1942_colormap_tiles_blob),
    _1942_tilemap(_1942_tilemap_blob) {
  last_coin = 0;

  _1942_sprites.data();
  _1942_tilemap.data();
  _1942_rom_cpu1_b0.data();
  _1942_rom_cpu2.data();
  _1942_rom_cpu1_b2.data();
  _1942_charmap.data();
  _1942_colormap_tiles.data();
}

void _1942::reset(void) {
  machineBase::reset();
  Ay8910::resetBank(ay);
}

void _1942::start(void) {
  rom_cpu1_ptr = _1942_rom_cpu1.data();
  rom_cpu2_ptr = _1942_rom_cpu2.data();
  rom_cpu1_b0_ptr = _1942_rom_cpu1_b0.data();
  rom_cpu1_b1_ptr = _1942_rom_cpu1_b1.data();
  rom_cpu1_b2_ptr = _1942_rom_cpu1_b2.data();

  // RAM mapping
  // 0000-0fff    4k main CPU work RAM
  // 1000-17ff    2k fgvram
  // 1800-1fff    2k audio CPU work RAM
  // 2000-23ff    1k bgvram
  // 2400-247f   128 spriteram (below a page: ioRead / ioWrite)
  Z80Map &main = maps[0];
  main.mapRead(0x0000, 0x7fff, rom_cpu1_ptr);
  mapBank();
  main.mapRead(0xd000, 0xd7ff, memory + 0x1000);
  main.mapWrite(0xd000, 0xd7ff, memory + 0x1000);
  main.mapRead(0xd800, 0xdbff, memory + 0x2000);
  main.mapWrite(0xd800, 0xdbff, memory + 0x2000);
  main.mapRead(0xe000, 0xefff, memory);
  main.mapWrite(0xe000, 0xefff, memory);

  Z80Map &audio = maps[1];
  audio.mapRead(0x0000, 0x3fff, rom_cpu2_ptr);
  audio.mapRead(0x4000, 0x47ff, memory + 0x1800);
  audio.mapWrite(0x4000, 0x47ff, memory + 0x1800);

  selectCpu(0, maps[0]);
}

// CPU1 banked ROM at 8000-bfff: bank 1 holds 8 KB, the rest of the window
// and banks 3+ read 0xff (ioRead)
void _1942::mapBank() {
  Z80Map &main = maps[0];
  main.unmap(0x8000, 0xbfff);
  if(_1942_bank == 0) {
    main.mapRead(0x8000, 0xbfff, rom_cpu1_b0_ptr);
  } else if(_1942_bank == 1) {
    main.mapRead(0x8000, 0x9fff, rom_cpu1_b1_ptr);
  } else if(_1942_bank == 2) {
    main.mapRead(0x8000, 0xbfff, rom_cpu1_b2_ptr);
  }
}

unsigned char _1942::ioRead(unsigned short Addr) {
  if(current_cpu == 0) {
    // if(Addr == 0xe0a5) return 2;  // invincibility

    // 128 byte spriteram
    if((Addr & 0xff80) == 0xcc00)
      return memory[Addr - 0xcc00 + 0x2400];

    // ------------ dip/ctrl io -----------
    
    // COIN1,COIN2,X,SERVICE1,X,START2,START1
    if(Addr == 0xc000) {
      unsigned char keymask = input->buttons_get();
      unsigned char retval = 0xff;
      if ((keymask & BUTTON_COIN) && (last_coin==0)) retval &= ~0x80;
      if (keymask & BUTTON_START) retval &= ~0x01;
      // if (keymask & BUTTON_COIN) printf("last_coin=0x%02x retval=0x%02x\n", last_coin, retval);
      last_coin = keymask & BUTTON_COIN;
      return retval;
    }
    
    // P1: X,X,B2,B1,U,D,L,R
    if(Addr == 0xc001) {
      unsigned int  keymask = input->buttons_get();
      unsigned char retval = 0xff;
      if(keymask & BUTTON_RIGHT) retval &= ~0x01;
      if(keymask & BUTTON_LEFT)  retval &= ~0x02;
      if(keymask & BUTTON_DOWN)  retval &= ~0x04;
      if(keymask & BUTTON_UP)    retval &= ~0x08;
      if(keymask & BUTTON_FIRE  || keymask & BUTTON_L1) retval &= ~0x10; // ABXY  + L1 fire
      if(keymask & (BUTTON_START | BUTTON_B | BUTTON_R1)) retval &= ~0x20; // START, B, R1 loop
      last_coin = keymask & BUTTON_COIN;
      return retval;
    }
    
    // P2: X,X,B2,B1,U,D,L,R
    if(Addr == 0xc002) return 0xff;
    
    // DIP A
    if(Addr == 0xc003) return (unsigned char)~_1942_DIP_A;
    
    // DIP B
    if(Addr == 0xc004) return (unsigned char)~_1942_DIP_B;
    
  } else {
    // read sound command from latch from main CPU
    if(Addr == 0x6000)
      return _1942_sound_latch;
  }  
  return 0xff;
}

void _1942::ioWrite(unsigned short Addr, unsigned char Value) {
  if(current_cpu == 0) {
    // 128 byte spriteram
    if((Addr & 0xff80) == 0xcc00) {
      memory[Addr - 0xcc00 + 0x2400] = Value;
      return;
    }
    
    if((Addr & 0xfff0) == 0xc800) {    
      if(Addr == 0xc800) {
	      _1942_sound_latch = Value;
	      return;
      }
      
      if(Addr == 0xc802) {
	      _1942_scroll = Value | (_1942_scroll & 0xff00);
	      return;
      }
      
      if(Addr == 0xc803) {
	      _1942_scroll = (Value << 8)|(_1942_scroll & 0xff);
	      return;
      }
      
      if(Addr == 0xc804) {
	      // bit 7: flip screen
	      // bit 4: cpu b reset
	      // bit 0: coin counter
	      sub_cpu_reset = Value & 0x10;
	
	      if(sub_cpu_reset) {
	        ResetZ80(&cpu[1]);
	      }
	      return;
      }
      
      if(Addr == 0xc805) {
	      _1942_palette = Value;
	      return;
      }
      
      if(Addr == 0xc806) {
	      _1942_bank = Value;
	      mapBank();
	      return;
      }
    }    
  } else {
    // AY's
    if((Addr & 0x8000) == 0x8000) {
      int chip = (Addr & 0x4000) != 0;
      
      if(Addr & 1) ay[chip].write(_1942_ay_addr[chip], Value);
      else   	   _1942_ay_addr[chip] = Value & 15;
      
      return;
    }
  }
} 

void _1942::run_frame(void) {
  selectCpu(0, maps[0]);
  game_started = 1;
      
  for(char f = 0; f < 4; f++) {
    for(int i = 0; i < INST_PER_FRAME / 3; i++) {
      selectCpu(0, maps[0]);
      StepZ80(&cpu[0]); StepZ80(&cpu[0]); StepZ80(&cpu[0]); StepZ80(&cpu[0]);
      if(!sub_cpu_reset) {
        selectCpu(1, maps[1]);
        StepZ80(&cpu[1]); StepZ80(&cpu[1]); StepZ80(&cpu[1]);
      }
    }

    // RST 10h is the vblank IRQ
    if(f == 1) {
      vblank.publish([this](VideoState &v) {
        memcpy(v.sprite_ram, memory + SPRITE_RAM, sizeof(v.sprite_ram));
        v.scroll = _1942_scroll;
        v.palette = _1942_palette;
      });
    }

    // generate interrupts, main CPU two times per frame
    if(f & 1) {
      selectCpu(0, maps[0]);
      IntZ80(&cpu[0], 0xc7 | ((f & 2) ? (1 << 3) : (2 << 3)));
    }

    // sound CPU four times per frame
    if(!sub_cpu_reset) {
      // the audio CPU updates the AY registers exactly one time
      // during each interrupt.
      selectCpu(1, maps[1]);
      IntZ80(&cpu[1], INT_RST38);
    }
  }
}

void _1942::prepare_frame(void) {
  // Do all the preparations to render a screen.
  
  vblank.read(video);

  /* preprocess sprites */
  active_sprites = 0;
  for(int idx = 0; idx < 32 && active_sprites < 124; idx++) {
    struct sprite_S spr;         
    const unsigned char *sprite_base_ptr = video.sprite_ram + 4 * (31 - idx);
   
    if(sprite_base_ptr[3] && sprite_base_ptr[2]) {
      // unlike all other machine, 1942 has 512 sprites
      spr.code = (sprite_base_ptr[0] & 0x7f) +
        4*(sprite_base_ptr[1] & 0x20);

      spr.color = sprite_base_ptr[1] & 0x0f;
      spr.x = sprite_base_ptr[2] - 16;
      spr.y = 256 - (sprite_base_ptr[3] - 0x10 * (sprite_base_ptr[1] & 0x10));

      // store 9th code bit in flags
      spr.flags = (sprite_base_ptr[0] & 0x80) >> 7;

      // 16 .. 23 only on left screen
      if((idx >= 8) && (idx < 16))
        spr.flags |= 0x80;   // flag for "left screen half only"
  
      if((idx >= 0) && (idx < 8)) 
        spr.flags |= 0x40;   // flag for "right screen half only"
  
      // attr & 0xc0: double and quad height
      if((spr.y > -16) && (spr.y < 288) &&
         (spr.x > -16) && (spr.x < 224)) {      
      
        // save sprite in list of active sprites
        sprite[active_sprites++] = spr;

        // handle double and quad sprites
        if(sprite_base_ptr[1] & 0xc0) {
          spr.x += 16;
          spr.code += 1;
          if(spr.x < 224) {
            sprite[active_sprites++] = spr;
            if(sprite_base_ptr[1] & 0x80) {
              spr.x += 16;
              spr.code += 1;
              if(spr.x < 224) {
                sprite[active_sprites++] = spr;
                spr.x += 16;
                spr.code += 1;
                if(spr.x < 224)
                  sprite[active_sprites++] = spr;
              }
            }
          }
        }
      }
    }
  }
}

// bg: 16 x 16 tiles, 14 per row of the 512 line plane. A strip shows the
// tile row at panel line y and, when that row ends inside the strip, the
// next one.
void _1942::drawBg(const blit::Strip &strip) {
  static const int HIDDEN_LINES = 8 * (32 - 2);  // top two unused rows, scroll 0
  const int line = (video.scroll - strip.top - HIDDEN_LINES) & 511;
  const int trow = ((line - 1) & 511) >> 4;
  const int y = strip.top - ((16 - line) & 15);

  drawBgRow(strip, trow, y);
  if (y + 16 < strip.top + blit::LINES) {
    drawBgRow(strip, (trow - 1) & 31, y + 16);
  }
}

void _1942::drawBgRow(const blit::Strip &strip, int trow, int y) {
  const unsigned short addr = 0x2000 + 32 * trow + 1;
  for (int col = 0; col < 14; col++) {
    const unsigned char attr = memory[addr + col + 16];
    const unsigned short chr = memory[addr + col] + ((attr & 0x80) << 1);
    const uint8_t flip = ((attr & 0x40) ? FLIP_PIXELS : FLIP_NONE) |
                         ((attr & 0x20) ? FLIP_ROWS : FLIP_NONE);
    const blit::Cells<uint32_t> tile = {_1942_tilemap[chr], 16, 16};
    blit::draw(strip, tile, 16 * col, y, flip, _1942_colormap_tiles[video.palette][attr & 31],
               blit::ALL);
  }
}

void _1942::drawChar(const blit::Strip &strip, int col) {
  // screen is rotated
  const unsigned short addr = tileaddr[35 - (strip.top >> 3)][27 - col];
  unsigned short chr = memory[0x1000 + addr];
  if (chr == 0x30) {  // empty space
    return;
  }

  const unsigned char attr = memory[0x1400 + addr];
  if (attr & 0x80) {
    chr += 256;
  }

  // colorprom sb-0.f1 contains 64 color groups
  const blit::Cells<uint16_t> cells = {_1942_charmap[chr], 8, 8};
  blit::draw(strip, cells, 8 * col, strip.top, FLIP_NONE, _1942_colormap_chars[attr & 63],
             blit::SKIP_PEN0);
}

// Sprites 0-7 show only right of column 113, 8-15 only left of it.
void _1942::drawSprite(const blit::Strip &strip, const sprite_S &spr) {
  static const int HALF = 113;
  static const uint16_t PEN_CLEAR = 15;

  blit::Strip half = strip;
  if (spr.flags & 0x80) {
    half.right = HALF;
  }
  if (spr.flags & 0x40) {
    half.left = HALF;
  }

  const blit::Cells<uint32_t> cells = {_1942_sprites[spr.code + 256 * (spr.flags & 1)], 16, 16};
  blit::draw(half, cells, spr.x, spr.y, FLIP_NONE, _1942_colormap_sprites[4 * (spr.color & 15)],
             (uint16_t)~(1u << PEN_CLEAR));
}

void _1942::render_row(short row) {
  if ((row < 2) || (row >= 34)) {
    return;
  }

  const blit::Strip strip(frame_buffer, 224, 8 * row);
  drawBg(strip);

  for (unsigned char s = 0; s < active_sprites; s++) {
    // check if sprite is visible on this row
    if ((sprite[s].y < 8 * (row + 1)) && ((sprite[s].y + 16) > 8 * row)) {
      drawSprite(strip, sprite[s]);
    }
  }

  // render 28 tile character columns per row
  for (int col = 0; col < 28; col++) {
    drawChar(strip, col);
  }
}

const Logo &_1942::logo(void) {
  return _1942_logo;
}

#ifdef LED_PIN
void _1942::gameLeds(CRGB *leds) {
  static const CRGB _1942_bg_leds[] =
  {
     CRGB(0x001000), CRGB(0x00FF00), CRGB(0x00FF20), CRGB(0x00FFFF), 
     CRGB(0x0040FF), CRGB(0x0000FF), CRGB(0x000020), CRGB(0x000000)
  };

  static char sub_cnt = 0;
  if(sub_cnt++ == 4) {
    sub_cnt = 0;
      
    static char led = 0;
      
    char il = (led < NUM_LEDS) ? led : ((2 * NUM_LEDS - 2) - led);
    for(char c = 0; c < (NUM_LEDS + 1) / 2; c++)
      leds[NUM_LEDS - 1 - c] = leds[c] = _1942_bg_leds[(c + led) % (sizeof(_1942_bg_leds) / sizeof(CRGB))];
        
    led = (led + 1) % (sizeof(_1942_bg_leds) / sizeof(CRGB));
  }
}

const CRGB _1942::MENU_LEDS[NUM_LEDS] = {LED_WHITE, LED_BLACK, LED_GREEN, LED_GREEN, LED_GREEN, LED_BLACK, LED_WHITE};
#endif

#endif // GAME_1942
