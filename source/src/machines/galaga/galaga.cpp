#include "../../catalog.h"
#ifdef GAME_GALAGA

#include "galaga.h"
#include "../../emulation/blit.h"

// render strip width (renderWidth())
static const int16_t GALAGA_STRIP_W = 224;

// Every CPU has its own ROM at 0x0000 and the same 8 KB of RAM at 0x8000.
// Writes to its first 1 KB stay with ioWrite: one of them is the boot
// marker.
void galaga::start(void) {
  const unsigned char *rom[CPUS] = {galaga_rom_cpu1.data(), galaga_rom_cpu2.data(), galaga_rom_cpu3.data()};
  static const uint16_t ROM_END[CPUS] = {0x3fff, 0x0fff, 0x0fff};

  for(uint8_t c = 0; c < CPUS; c++) {
    maps[c].mapRead(0x0000, ROM_END[c], rom[c]);
    maps[c].mapRead(0x8000, 0x9fff, memory);
    maps[c].mapWrite(0x8400, 0x9fff, memory + 0x0400);
  }
  selectCpu(0, maps[0]);
}

unsigned char galaga::ioRead(unsigned short Addr) {
  // latch
  if((Addr & 0xfff8) == 0x6800) {
    unsigned char dip_a = (GALAGA_DIPA & (0x80 >> (Addr&7))) ? 0:1;
    unsigned char dip_b = ((GALAGA_DIPB | (input->demoSoundsOff() ? 0 : GALAGA_DIPB_DEMO_SND)) & (0x80 >> (Addr&7))) ? 0:2;    
    return dip_a + dip_b;
  }
  
  // 0x7100 namco_06xx_device, ctrl_r, ctrl_w
  if((Addr&0xfe00) == 0x7000) {
    if(Addr & 0x100) {
      return namco_busy ? 0x00 : 0x10;   // cmd ack (game_ctrl.s L1024)
    } 
    else  {
      unsigned char retval = 0x00;
      
      if(cs_ctrl & 1) {   // bit[0] -> 51xx selected
        if(!credit_mode) {
          // galaga doesn't seem to use the button mappings in byte 1 and 2 in 
          // non-credit mode. So we don't implement that
          unsigned char map71[] = { 0b11111111, 0xff, 0xff };
          if(namco_cnt > 2) return 0xff;
          
          retval = map71[namco_cnt];
        } 
        else {
          static unsigned char prev_mask = 0;
          static unsigned char fire_pending = 0;

          // byte 0 is credit in BCD, byte 1 and 2: ...FLURD 
          unsigned char mapb1[] = { (unsigned char)(16*(credit/10) + credit % 10), 0b11111111, 0b11111111 };

          // get a mask of currently pressed keys
          unsigned char keymask = input->buttons_get();
          
          // report directions directly
          if(keymask & BUTTON_LEFT)  mapb1[1] &= ~0x08;
          if(keymask & BUTTON_UP)    mapb1[1] &= ~0x04;
          if(keymask & BUTTON_RIGHT) mapb1[1] &= ~0x02;
          if(keymask & BUTTON_DOWN)  mapb1[1] &= ~0x01;
          
          if ((keymask & BUTTON_FIRE) && !(prev_mask & BUTTON_FIRE)) {
            fire_pending = 1;
          }
          if (fire_pending && namco_cnt == 1) {
            mapb1[1] &= ~0x10;
            fire_pending = 0;
          }
          
          // 51xx leaves credit mode when user presses start? Nope ...
          if((keymask & BUTTON_START) && !(prev_mask & BUTTON_START) && credit)
            credit -= 1;
          
          if((keymask & BUTTON_COIN) && !(prev_mask & BUTTON_COIN) && (credit < 99))
            credit += 1;
          
          if(namco_cnt > 2) return 0xff;
          
          retval = mapb1[namco_cnt];
          prev_mask = keymask;
        }
        namco_cnt++;
      }
      return retval;
    }
  }

  return 0xff;
}

void galaga::ioWrite(unsigned short Addr, unsigned char Value) {
  if(Addr < 16384) return;   // ignore rom writes

  // 0x8000-0x83ff, the rest of the RAM is mapped
  if((Addr & 0xe000) == 0x8000) {
    memory[Addr-0x8000] = Value;

    // Score-clear write (gg1-4.s L1725) is in this range; the return below would skip it.
    if(Value == 0 && Addr == 0x8210)
      game_started = 1;

    return;
  }

  // namco 06xx
  if((Addr & 0xf800) == 0x7000) {
    
    if(Addr & 0x100) {  // 7100
      // see task_man.s L450
      namco_cnt = 0;
      cs_ctrl = Value;
      namco_busy = 5000;   // this delay is important for proper startup 
      
    } else {            // 7000
      if(cs_ctrl & 8) {   // bit[3] -> 54xx selected
        n54.write(Value, cs_ctrl);
      }

      if(cs_ctrl & 1) {
        if(coincredMode) {
          coincredMode--;
          return;
        }
        switch(Value) {
          case 1:
            // main cpu sets coin and cred mode for both players (four bytes)
            coincredMode = 4;
            break;
          case 2:
            credit_mode = 1;
            break;        
          case 3: // disable joystick remapping
          case 4: // enable joystick remapping
            break;          
          case 5:
            credit_mode = 0;
            break;
        }
        namco_cnt++;
      }
    }    
  }
  if((Addr & 0xffe0) == 0x6800) {
    int offset = Addr - 0x6800;
    Value &= 0x0f;
    
    if(soundregs[offset] != Value)
      soundregs[offset] = Value;
    
    return;
  }
  
  if((Addr & 0xfffc) == 0x6820) {
    if((Addr & 3) < 3)
      irq_enable[Addr & 3] = Value;
    else {
      sub_cpu_reset = !Value;
      credit_mode = 0;   // this also resets the 51xx
      n54.hold(sub_cpu_reset);
      
      if(sub_cpu_reset) {
        ResetZ80(&cpu[1]);
        ResetZ80(&cpu[2]);
      }
    }
    return;
  }
  
  if((Addr & 0xfff0) == 0xa000) {
    if(Value & 1)  starcontrol |=  (1<<(Addr & 7));   // set bit
    else           starcontrol &= ~(1<<(Addr & 7));   // clear bit
    return;
  }
  
#if 0
  // inject a fixed score to be able to check hiscore routines easily
  if(game_started && (Addr == 0x8000 + 1020) && (memory[1017] == 0) && (memory[1018] == 0x24)) {
    // start with score = 23450
    memory[1020] = 2; memory[1019] = 3; memory[1018] = 4; memory[1017] = 5; 
  }     
#endif
}

void galaga::run_frame(void) {
  for(int i=0; i < INST_PER_FRAME; i++) {
    selectCpu(0, maps[0]);
    StepZ80(&cpu[0]); StepZ80(&cpu[0]); StepZ80(&cpu[0]); StepZ80(&cpu[0]);
    if(!sub_cpu_reset) {
      selectCpu(1, maps[1]);
      StepZ80(&cpu[1]); StepZ80(&cpu[1]); StepZ80(&cpu[1]); StepZ80(&cpu[1]);       
      selectCpu(2, maps[2]);
      StepZ80(&cpu[2]); StepZ80(&cpu[2]); StepZ80(&cpu[2]); StepZ80(&cpu[2]);       
    }

    if(namco_busy) namco_busy--;

    // nmi counter for cpu0
    if((cs_ctrl & 0xe0) != 0) {
      // ctr_ctrl[7:5] * 64 * 330ns (hl)->(de)
      if(nmi_cnt < (cs_ctrl >> 5) * 64) {
        nmi_cnt++;
      } else {
        selectCpu(0, maps[0]);
        IntZ80(&cpu[0], INT_NMI);
        nmi_cnt = 0;          
      }
    } 

    // run cpu2 nmi at ~line 64 and line 192
    if(!sub_cpu_reset && !irq_enable[2] &&
       ((i == INST_PER_FRAME / 4) || (i == 3 * INST_PER_FRAME / 4))) {
      selectCpu(2, maps[2]);
      IntZ80(&cpu[2], INT_NMI);
    }
  }
    
  // advance per emulated frame, independent of display rate
  static const signed char speeds[8] = { -1, -2, -3, 0, 3, 2, 1, 0 };
  stars_scroll += speeds[starcontrol & 7];

  if(irq_enable[0]) {
    selectCpu(0, maps[0]);
    IntZ80(&cpu[0], INT_RST38);
  }

  if(!sub_cpu_reset && irq_enable[1]) {
    selectCpu(1, maps[1]);
    IntZ80(&cpu[1], INT_RST38);
  }
}

// any pixel of a 16 x 16 sprite on the 224 x 288 screen
static inline bool onScreen(const sprite_S &spr) {
  return spr.y > -16 && spr.y < 288 && spr.x > -16 && spr.x < 224;
}

void galaga::prepare_frame(void) {
// Do all the preparations to render a screen.

#ifdef LED_PIN
  led_state = 0;
#endif
  
  // MAME galaga_state::draw_sprites: sprite 63 drawn last (on top), a
  // doubled sprite is 2 or 4 parts, flip swaps the parts
  static const uint8_t PART[2][2] = {{0, 1}, {2, 3}};

  active_sprites = 0;
  for(int idx = 0; idx < 64 && active_sprites < 92; idx++) {
    const unsigned char *ram = memory + 2*idx;
    if (ram[0x1b80 + 1] & 2) {
      continue;  // hidden
    }

    struct sprite_S spr;
    spr.code = ram[0x0b80] & 0x7f;
    spr.color = ram[0x0b80 + 1];
    spr.flags = ram[0x1b80];
    spr.x = ram[0x1380] - 17;
    spr.y = ram[0x1380 + 1] + 0x100*(ram[0x1b80 + 1] & 1) - 40;

#ifdef LED_PIN
    if(onScreen(spr)) {
      check_galaga_sprite(&spr);
    }
#endif

    // MAME sizex runs along our y, sizey along our x (right to left)
    const int flipx = spr.flags & 1, flipy = (spr.flags >> 1) & 1;
    const int sizex = (spr.flags >> 2) & 1, sizey = (spr.flags >> 3) & 1;
    const int line = ((257 - ram[0x1380] - 16*sizey) & 0xff) - 32;  // MAME sy
    const unsigned char code = spr.code;
    const int16_t y0 = spr.y;

    for(int y = 0; y <= sizey; y++) {
      for(int x = 0; x <= sizex; x++) {
        spr.code = code + PART[y ^ (sizey & flipy)][x ^ (sizex & flipx)];
        spr.x = 208 - line - 16*y;
        spr.y = y0 + 16*x;
        if(onScreen(spr)) {
          sprite[active_sprites++] = spr;
        }
      }
    }
  }

  // latch once per displayed frame so all rows scroll alike
  stars_scroll_y = stars_scroll;
}

void galaga::check_galaga_sprite(struct sprite_S *spr) {
  if(game_started) {
    // this is a visible sprite. Extract information for LEDs if needed
    // printf("SPR %d = %d @ %d %d\n", idx, spr.code, spr.x, spr.y);

    // sprite code 6 at y == 257 is the players ship,
    // below are remaining ships (which we ignore)
    if(spr->code >= 0 && spr->code <= 7 && spr->y <= 257) {
      // printf("SHIP %d/%d @ %d %d\n", spr->code, spr->color, spr->x, spr->y);

      if(spr->y == 257 && spr->code == 6)
              led_state = 1;    // normal fighter
            
      // color 9 is regular ship color, color 7 is red captured one
      if(spr->color == 7)
              led_state = 2;    // captured fighter
    }

    // check for exploding enemies
    if(spr->code >= 0x41 && spr->code <= 0x4b) {
      // printf("EXPLODE %d @ %d/%d\n", spr->code-0x41, spr->x, spr->y);
      led_state = 3 + spr->code-0x41;
    }
    
    // check for score marks
    // if(spr->code >= 0x34 && spr->code <= 0x3a)
    //   printf("SCORE %d @ %d/%d\n", spr->code-0x34, spr->x, spr->y);
  }
}

// draw a single 8x8 tile
void galaga::blit_tile(short row, char col) {
  unsigned short addr = tileaddr[row][col];

  // skip blank galaga tiles (0x24) in rendering  
  if(memory[addr] == 0x24) return;
  
  const blit::Strip strip = {frame_buffer, GALAGA_STRIP_W, (int16_t)(8 * row)};
  const blit::Cells<uint16_t> tile = {galaga_tilemap[memory[addr]], 8, 8};
  const unsigned short *colors = galaga_colormap_tiles[memory[0x400 + addr] & 63];

  // pen 0 shows the stars and sprites below
  blit::draw(strip, tile, 8 * col, 8 * row, FLIP_NONE, colors, blit::SKIP_PEN0);
}

// render a single 16x16 sprite. This is called multiple times for
// double sized sprites. This renders onto a single 224 x 8 tile row
// thus will be called multiple times even for single sized sprites
void galaga::blit_sprite(short row, unsigned char s) {
  const unsigned short *colors = galaga_colormap_sprites[sprite[s].color & 63];
  if(colors[0] != 0) return;   // not a valid colormap entry

  const blit::Strip strip = {frame_buffer, GALAGA_STRIP_W, (int16_t)(8 * row)};
  // uint32_t[16] rows of 16 pixels = the same bytes as 2bpp cells
  const blit::Cells<uint16_t> spr = {(const uint16_t *)galaga_sprites[sprite[s].code], 16, 16};

  // black is transparent
  blit::draw(strip, spr, sprite[s].x, sprite[s].y, sprite[s].flags & 3, colors,
             blit::opaqueByColor(colors, 4));
}

void galaga::render_stars_set(short row, const struct galaga_star *set) {    
  for(char star_cntr = 0;star_cntr < 63 ;star_cntr++) {
    const struct galaga_star *s = set+star_cntr;

    unsigned short x = (244 - s->x) & 0xff;
    unsigned short y = ((s->y + stars_scroll_y) & 0xff) + 16 - row * 8;

    if(y < 8 && x < 224)
      frame_buffer[224*y + x] = s->col;
  }     
}

void galaga::render_row(short row) {
  if(starcontrol & 0x20) {
    /* two sets of stars controlled by these bits */
    render_stars_set(row, galaga_star_set[(starcontrol & 0x08)?1:0]);
    render_stars_set(row, galaga_star_set[(starcontrol & 0x10)?3:2]);
  }
  
  // render sprites
  for(unsigned char s=0;s<active_sprites;s++) {
    // check if sprite is visible on this row
    if((sprite[s].y < 8*(row+1)) && ((sprite[s].y+16) > 8*row))
      blit_sprite(row, s);
  }
  
  // render 28 tile columns per row
  for(char col=0;col<28;col++)
    blit_tile(row, col);
} 

// WSG plus the 54xx explosion noise per sample
void galaga::renderAudio(int16_t *out, int n) {
  wsg.render(soundregs, galaga_wavetable, out, n);
  for (int i = 0; i < n; i++) {
    out[i] += n54.render();
  }
}

const Logo &galaga::logo(void) {
  return galaga_logo;
}

#ifdef LED_PIN
void galaga::gameLeds(CRGB *leds) {
  static const CRGB galaga_leds[][NUM_LEDS] = {
      {  LED_BLACK,  LED_BLACK,  LED_BLACK,  LED_BLACK,  LED_BLACK,  LED_BLACK,  LED_BLACK },  // 0
      {    LED_RED,   LED_BLUE,  LED_WHITE,  LED_WHITE,  LED_WHITE,   LED_BLUE,    LED_RED },  // 1
      {  LED_WHITE,   LED_BLUE,    LED_RED,    LED_RED,    LED_RED,   LED_BLUE,  LED_WHITE },  // 2
      {  LED_BLACK,  LED_BLACK,  LED_BLACK, LED_YELLOW,  LED_BLACK,  LED_BLACK,  LED_BLACK },  // 3   
      {  LED_BLACK,  LED_BLACK, LED_YELLOW,   LED_BLUE, LED_YELLOW,  LED_BLACK,  LED_BLACK },  // 4
      {  LED_BLACK, LED_YELLOW,   LED_BLUE,   LED_CYAN,   LED_BLUE, LED_YELLOW,  LED_BLACK },  // 5
      { LED_YELLOW,   LED_BLUE,   LED_CYAN,    LED_RED,   LED_CYAN,   LED_BLUE, LED_YELLOW },  // 6
      {   LED_BLUE,   LED_CYAN,    LED_RED,  LED_WHITE,    LED_RED,   LED_CYAN,   LED_BLUE },  // 7
      {   LED_CYAN,    LED_RED,  LED_WHITE, LED_YELLOW,  LED_WHITE,    LED_RED,   LED_CYAN },  // 8
      {    LED_RED,  LED_WHITE, LED_YELLOW,  LED_WHITE, LED_YELLOW,  LED_WHITE,    LED_RED },  // 9
      {  LED_WHITE, LED_YELLOW,  LED_WHITE,  LED_BLACK,  LED_WHITE, LED_YELLOW,  LED_WHITE },  // 10
      { LED_YELLOW,  LED_WHITE,  LED_BLACK,  LED_BLACK,  LED_BLACK, LED_WHITE,  LED_YELLOW },  // 11
      {  LED_WHITE,  LED_BLACK,  LED_BLACK,  LED_BLACK, LED_BLACK,  LED_BLACK,   LED_WHITE }   // 12
    };
  
  memcpy(leds, galaga_leds + led_state, NUM_LEDS*sizeof(CRGB));    
}

const CRGB galaga::MENU_LEDS[NUM_LEDS] = {LED_RED, LED_BLUE, LED_WHITE, LED_WHITE, LED_WHITE, LED_BLUE, LED_RED};
#endif

#endif // GAME_GALAGA
