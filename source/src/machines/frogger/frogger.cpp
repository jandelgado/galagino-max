#include "../../catalog.h"
#if defined(GAME_ANTEATER) || defined(GAME_FROGGER)

#include "frogger.h"
#include "frogger_logo.h"
#include "frogger_rom1.h"
#include "frogger_rom2.h"
#include "frogger_tilemap.h"
#include "frogger_spritemap.h"
#include "frogger_cmap.h"

// palette of a tile color: frogger has a very reduced color handling
static const uint8_t FROGGER_TILE_COLORS[8] = {0, 4, 1, 5, 2, 6, 3, 7};

// one AY: data at I/O 0x40, address at 0x80; 1 KB RAM mirrored over
// 0x4000-0x5fff; RC filter select at 0x6000-0x7fff; IRQ on the falling
// edge of bit 3 of PPI port C
static const KonamiSound::Layout FROGGER_SOUND = {
  KonamiSound::BUS_IO, 1, 0, {{0x80, 0x40}, {0x00, 0x00}},
  0x4000, 0x0400, 0x5fff, 0x6000, 0x7fff, KonamiSound::IRQ_FALLING,
  KonamiSound::TIMER_FROGGER, 1789772, 11
};

// Wait loops of the sound program for the next timer tick: port B is read
// by call 02c1 (out (80),a; in a,(40); ld b,a; ret):
//   013b: ld a,0f; call 02c1; and 08; jr nz,013b
//   0144: ld a,0f; call 02c1; and 08; jr z,0144
// A pass takes 79 cycles, the read comes 35 cycles in.
static const KonamiSound::IdleLoops FROGGER_IDLE = {
  {0x013b, 79, 35, 0x08, KonamiSound::STAY_SET, 0},
  {0x0144, 79, 35, 0x08, KonamiSound::STAY_CLEAR, 0},
};

static const uint16_t FROGGER_SOUND_ROM = 0x1800;
static const uint16_t FROGGER_SOUND_RAM = 0x1000;  // in `memory`

frogger::frogger() : frogger(FROGGER_SOUND, FROGGER_IDLE) { }

frogger::frogger(const KonamiSound::Layout &soundLayout, const KonamiSound::IdleLoops &soundIdle)
  : frogger_rom_cpu1(frogger_rom_cpu1_blob),
    frogger_rom_cpu2(frogger_rom_cpu2_blob),
    frogger_sprites(frogger_sprites_blob),
    frogger_tilemap(frogger_tilemap_blob),
    sound(soundLayout, soundIdle) { }

void frogger::start(void) {
  // 12 KB main ROM and 2 KB RAM, 6 KB audio ROM and 1 KB RAM. Tile RAM
  // (0xa800) and sprite RAM (0xb000) are write only: ioWrite.
  maps[0].mapRead(0x0000, 0x2fff, frogger_rom_cpu1.data());
  maps[0].mapRead(0x8000, 0x87ff, memory);
  maps[0].mapWrite(0x8000, 0x87ff, memory);
  sound.attach(frogger_rom_cpu2.data(), FROGGER_SOUND_ROM, memory + FROGGER_SOUND_RAM);
  sound.mapMemory(maps[1]);
  selectCpu(0, maps[0]);

  // rule D7: no first unpack after the emulation task started
  setBoard({frogger_tilemap.data(), frogger_sprites.data(), frogger_colormap, memory + 0x0800,
            memory + 0x0c00, FROGGER_TILE_COLORS, SCROLL_NIBBLES});
}

// main CPU: I/O; the audio CPU has nothing to read outside its map
unsigned char frogger::ioRead(unsigned short Addr) {
  if(current_cpu == 0) {
    // frogger reads from $4000 and if that returns $55 it jumps t0 $4001
    if(Addr == 0x4000) return 0x00;
    
    // watchdog
    if(Addr == 0x8800) return 0x00;
    
    // 0xc000 - 0xffff - 8255
    if((Addr & 0xc000) == 0xc000) {
      unsigned char keymask = input->buttons_get();
      unsigned char retval = 0xff;
      
      // e000 = IN0: Coin1,Coin0,L1,R1,Fire1A,CREDIT,Fire1B,U2      
      if(Addr == 0xe000) {
	      if(keymask & BUTTON_LEFT)  retval &= ~0x20;
	      if(keymask & BUTTON_RIGHT) retval &= ~0x10;
	      if(keymask & BUTTON_FIRE)  retval &= ~0x08;
	      if(keymask & BUTTON_COIN)  retval &= ~0x04;
      }
      
      // e002 = IN1: START1,START2,L2,R2,Fire2A,Fire2B,LIVES1,LIVES0
      if(Addr == 0xe002) {
	      retval = FROGGER_DIP1 | 0xfc;
	      if(keymask & BUTTON_START) retval &= ~0x80;
      }
      
      // e004 = IN2: -,D1,-,U1,UPRIGHT,COINS_P_PLAY,D2
      if(Addr == 0xe004) {
	      retval = FROGGER_DIP2 | 0xf9;
	      if(keymask & BUTTON_UP)    retval &= ~0x10;
	      if(keymask & BUTTON_DOWN)  retval &= ~0x40;
      }
      
      // e006 = ???      
      return retval;
    }
  }
  return 0xff;
}

void frogger::ioWrite(unsigned short Addr, unsigned char Value) {
  // frogger main cpu 
  if(current_cpu == 0) {
    // tile ram
    if((Addr & 0xfc00) == 0xa800) {
      if(!game_started && Addr == 0xa800 + 800 && Value == 1)
	      game_started = 1;
      
      memory[Addr - 0xa800 + 0x800] = Value;  // map to 0x0800
      return;
    }
    
    // sprite ram
    if((Addr & 0xff00) == 0xb000) {
      memory[Addr - 0xb000 + 0xc00] = Value;   // map to 0x0c00
      return;
    }
    
    // unknown
    if(Addr == 0x8805) return;
    
    if(Addr == 0xb808) {
      irq_enable[0] = Value & 1;
      return;
    }
    
    if(Addr == 0xb80c) return;      // flip screen Y
    if(Addr == 0xb810) return;      // flip screen X
    if(Addr == 0xb818) return;      // coin counter 1
    if(Addr == 0xb81c) return;      // coin counter 2
    
    // AY
    if((Addr & 0xc000) == 0xc000) {
      if(Addr == 0xd000) {
	      // PA goes to AY port A and can be read by SND CPU through the AY
	      sound.latch(Value);
	      return;
      }

      if(Addr == 0xd002) {
	      // bit 3: audio IRQ, bit 4 is "am pm", other bits go to connector
	      sound.irq(Value & 8);
	      return;
      }
      
      if(Addr == 0xd006) return;  // ignore write to first 8255 control register	
      if(Addr == 0xe006) return;  // ignore write to second 8255 control register
    }
    return;
  }

  // audio CPU: RC filter select
  sound.wr(Addr, Value);
}

void frogger::outZ80(unsigned short Port, unsigned char Value) {
  if(current_cpu == 1) {
    sound.out(Port & 0xff, Value);
  }
}

unsigned char frogger::inZ80(unsigned short Port) {
  if(current_cpu == 1) {
    return sound.in(Port & 0xff);
  }
  return 0;
}

void frogger::run_frame(void) {
  sound.beginFrame(INST_PER_FRAME);
  for(int i=0;i<INST_PER_FRAME;i++) {
    // audio CPU speed is crucial here as it determines the
    // audio playback rate
    selectCpu(0, maps[0]); StepZ80(&cpu[0]); StepZ80(&cpu[0]); StepZ80(&cpu[0]); StepZ80(&cpu[0]);
    selectCpu(1, maps[1]); sound.run(cpu[1]);
  }
  sound.endFrame();
      
  if(irq_enable[0]) {
    selectCpu(0, maps[0]);
    IntZ80(&cpu[0], INT_NMI);
  }
}

void frogger::prepare_frame(void) {
  active_sprites = 0;
  // frogger supports a total of 8 sprites of 8x8 size
  for(int idx=7;idx>=0 && active_sprites < 92;idx--) {
    // sprites are stored at 0x0c40
    unsigned char *sprite_base_ptr = memory + 0xc40 + 4*idx;
    struct sprite_S spr;     

    if(sprite_base_ptr[3]) {
      spr.x = sprite_base_ptr[0];
      // byte 0 nibbles swapped (MAME m_frogger_adjust), then as
      // galaxianBoard::scanSprites
      spr.x = (((spr.x << 4) & 0xf0) | ((spr.x >> 4) & 0x0f)) - 16 - (idx < 3);
      spr.y = sprite_base_ptr[3] + 17;
      spr.color = sprite_base_ptr[2] & 7;
      spr.color = ((spr.color >> 1) & 0x03) | ((spr.color << 2) & 0x04);
      spr.code = sprite_base_ptr[1] & 0x3f;
      spr.flags = (sprite_base_ptr[1] >> 6) & 3;

      if((spr.y > -16) && (spr.y < 288) && (spr.x > -16) && (spr.x < 224))
      	sprite[active_sprites++] = spr;
    }    
  }
}

void frogger::render_row(short row) {
  // MAME frogger_draw_background: river (0, 0, 0x47) for native x < 128,
  // panel lines 16-143
  if (row >= 2 && row <= 17) {
    static const unsigned short RIVER = 0x0800;  // byte-swapped RGB565
    for (int i = 0; i < 224 * 8; i++) frame_buffer[i] = RIVER;
  }

  // don't render lines 0, 1, 34 and 35
  if(row <= 1 || row >= 34) return;

  // in frogger scroll will only affect rows
  // water:  8/ 9, 10/11, 12/13, 14/15, 16/17
  // road:  20/21, 22/23, 24/25, 26/27, 28/29
  drawTiles(row);
  drawSprites(row);
}

const Logo &frogger::logo(void) {
  return frogger_logo;
}

#ifdef LED_PIN
void frogger::gameLeds(CRGB *leds) {
  // frogger: slow yellow on green "knight rider" ...
    // and also do the marquee LEDs
  static constexpr LedDotFx DOT = {33, LedPath::BOUNCE, LED_YELLOW, LED_BLACK,
                                   {LED_GREEN, LED_GREEN, LED_GREEN, LED_GREEN,
                                    LED_GREEN, LED_GREEN, LED_GREEN}};
  ledDot(leds, led_state, DOT);
}

const CRGB frogger::MENU_LEDS[NUM_LEDS] = {LED_RED, LED_GREEN, LED_YELLOW, LED_YELLOW, LED_YELLOW, LED_GREEN, LED_RED};
#endif

#endif // frogger games
