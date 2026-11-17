#include "../../catalog.h"
#ifdef GAME_SUPERCOBRA

#include "supercobra.h"
#include <algorithm>
#include "supercobra_main_rom.h"
#include "supercobra_audio_rom.h"
#include "supercobra_spritemap.h"
#include "supercobra_tilemap.h"
#include "supercobra_cmap.h"

// Wait loops of the sound program, as scramble's (pass 48 cycles, read 18 in):
//   02e5: ld a,0f; out (40),a; in a,(80); and 80; jr nz,02e5
//   02ef: ld a,0f; out (40),a; in a,(80); and 80; jr z,02ef
static const KonamiSound::IdleLoops SUPERCOBRA_IDLE = {
  {0x02e5, 48, 18, 0x80, KonamiSound::STAY_SET, 0},
  {0x02ef, 48, 18, 0x80, KonamiSound::STAY_CLEAR, 0},
};

supercobra::supercobra()
  : scramble(SUPERCOBRA_IDLE),
    supercobra_audio_rom(supercobra_audio_rom_blob),
    supercobra_main_rom(supercobra_main_rom_blob),
    supercobra_spritemap(supercobra_spritemap_blob),
    supercobra_tilemap(supercobra_tilemap_blob) {}

// supercobra has its own ROMs and RAM layout: replaces scramble::start()'s map.
void supercobra::start(void) {
  scramble::start();
  mapBoard(supercobra_main_rom.data(), CPU1_ROM_SIZE, supercobra_audio_rom.data(), cpu2_ram);

  // RAM and both video RAMs fill 0x8000-0x8fff and are contiguous in `memory`
  static_assert(CPU1_VRAM2_ADDR + CPU1_VRAM2_SIZE == CPU1_RAM_ADDR + 0x1000 &&
                CPU1_VRAM2_OFFSET + CPU1_VRAM2_SIZE == CPU1_RAM_OFFSET + 0x1000, "main RAM is not one block");
  maps[0].mapRead(CPU1_RAM_ADDR, CPU1_RAM_ADDR + 0x0fff, cpu_ram);
  maps[0].mapWrite(CPU1_RAM_ADDR, CPU1_RAM_ADDR + 0x0fff, cpu_ram);

  // rule D7: no first unpack after the emulation task started
  setBoard({supercobra_tilemap.data(), supercobra_spritemap.data(), supercobra_colormap, video.vram,
            video.attr, COLOR_DIRECT, SCROLL_PLAIN});
}

void supercobra::init(Input *input, unsigned short *framebuffer, sprite_S *spritebuffer, unsigned char *memorybuffer) {
  scramble::init(input, framebuffer, spritebuffer, memorybuffer);

  cpu_ram       = memory + CPU1_RAM_OFFSET;
  video_ram1    = memory + CPU1_VRAM1_OFFSET;
  video_ram2    = memory + CPU1_VRAM2_OFFSET;
  attribute_ram = memory + CPU1_ATTR_OFFSET;
  sprite_ram    = memory + CPU1_SPRITE_OFFSET;
  bullet_ram    = memory + CPU1_BULLET_OFFSET;
  cpu_ram2      = memory + CPU1_RAM2_OFFSET;
  obj_ram       = memory + CPU1_OBJRAM_OFFSET;
  cpu2_ram      = memory + CPU2_RAM_OFFSET;
}

// main CPU: object RAM and I/O at 0x9000; the audio CPU has nothing to read
// outside its map
unsigned char supercobra::ioRead(unsigned short Addr) {

  if(current_cpu == 0) {
    //if (Addr >= CPU1_OBJRAM_ADDR && Addr < CPU1_OBJRAM_ADDR + CPU1_OBJRAM_SIZE)
    //  return obj_ram[Addr - CPU1_OBJRAM_ADDR];

    if (Addr >= CPU1_ATTR_ADDR && Addr < CPU1_ATTR_ADDR + CPU1_ATTR_SIZE)
      return attribute_ram[Addr - CPU1_ATTR_ADDR];

    if (Addr >= CPU1_SPRITE_ADDR && Addr < CPU1_SPRITE_ADDR + CPU1_SPRITE_SIZE)
      return sprite_ram[Addr - CPU1_SPRITE_ADDR];

    if (Addr >= CPU1_BULLET_ADDR && Addr < CPU1_BULLET_ADDR + CPU1_BULLET_SIZE)
      return bullet_ram[Addr - CPU1_BULLET_ADDR];

    if (Addr >= CPU1_RAM2_ADDR && Addr < CPU1_RAM2_ADDR + CPU1_RAM2_SIZE)
      return cpu_ram2[Addr - CPU1_RAM2_ADDR];

    unsigned char keymask;
    unsigned char retval;
    unsigned char bit;

    switch (Addr) {
      case 0x6000: // once on boot ???
        return 0xff;
      case 0xb000: // Watchdog
        return 0xff;
      case 0x9800: // PPI0 - Port A - IN0
        keymask = input->buttons_get();
        retval = SUPERCOBRA_IN0_VALUE;

        if(keymask & BUTTON_COIN)  retval &= ~0x80;
        if(keymask & BUTTON_LEFT)  retval &= ~0x20;
        if(keymask & BUTTON_RIGHT) retval &= ~0x10;

        if(ignoreFireButton && !(keymask & BUTTON_FIRE) && !(keymask & BUTTON_START))
          ignoreFireButton = 0;

        if(!ignoreFireButton && (keymask & BUTTON_FIRE))  retval &= ~0x08; // Laser
        if(!ignoreFireButton && (keymask & (BUTTON_START | BUTTON_B))) retval &= ~0x02; // Bomb
        return retval;
      case 0x9801: // PPI0 - Port B
        retval = SUPERCOBRA_IN1_VALUE;
        keymask = input->buttons_get();

        if(!ignoreFireButton && (keymask & BUTTON_START)) retval &= ~0x80;
        return retval;
      case 0x9802: // PPI0 - Port C
        bit = (protectionResult >> 7) & 1;
        retval = bit ? SUPERCOBRA_IN2_VALUE1 : SUPERCOBRA_IN2_VALUE0;
        keymask = input->buttons_get();

        if(keymask & BUTTON_DOWN)  retval &= ~0x40;
        if(keymask & BUTTON_UP)    retval &= ~0x10;
        return retval;
      case 0xa000: // PPI1 - Port A
      case 0xa001: // PPI1 - Port B
        return 0xff;
      case 0xa002: // PPI1 - Port C
        return protectionResult;
    }

  }

  return 0xff;
}

void supercobra::ioWrite(unsigned short Addr, unsigned char Value) {
  if (current_cpu == 0) {
    //if (Addr >= CPU1_OBJRAM_ADDR && Addr < CPU1_OBJRAM_ADDR + CPU1_OBJRAM_SIZE) {
    //  obj_ram[Addr - CPU1_OBJRAM_ADDR] = Value;
    //  return;
    //}

    if (Addr >= CPU1_ATTR_ADDR && Addr < CPU1_ATTR_ADDR + CPU1_ATTR_SIZE) {
      attribute_ram[Addr - CPU1_ATTR_ADDR] = Value;
      return;
    }

    if (Addr >= CPU1_SPRITE_ADDR && Addr < CPU1_SPRITE_ADDR + CPU1_SPRITE_SIZE) {
      sprite_ram[Addr - CPU1_SPRITE_ADDR] = Value;
      return;
    }

    if (Addr >= CPU1_BULLET_ADDR && Addr < CPU1_BULLET_ADDR + CPU1_BULLET_SIZE) {
      bullet_ram[Addr - CPU1_BULLET_ADDR] = Value;
      return;
    }

    if (Addr >= CPU1_RAM2_ADDR && Addr < CPU1_RAM2_ADDR + CPU1_RAM2_SIZE) {
      cpu_ram2[Addr - CPU1_RAM2_ADDR] = Value;
      return;
    }

    switch (Addr) {
      case 0xa801: // NMI
        irq_enable[0] = Value & 1;
        return;
      case 0xa802: // Coin counter
        return;
      case 0xa803: // Blue background
        background_enable = Value & 1;
        game_started = 1;
        return;
      case 0xa804: // Stars enable
        stars_enabled = Value & 1;
        return;
      case 0xa806: // Flip Screen X
      case 0xa807: // Flip Screen Y
      case 0x9800: // PPI0 - Port A
      case 0x9801: // PPI0 - Port B
      case 0x9802: // PPI0 - Port C
      case 0x9803: // PPI0 - Control Register
      case 0xa003: // PPI1 - Control Register
      case 0xb005: // once on boot
        return;
      case 0xa000: // PPI1 - Port A goes to AY
        sound.latch(Value);
        return;
      case 0xa001: // PPI1 - Port B
        sound.irq(Value & 0x08);
        return;
      case 0xa002: // PPI1 - Port C
        protectionState = (protectionState << 4) | (Value & 0x0f);
        unsigned char num1 = (protectionState >> 8) & 0x0f;
        unsigned char num2 = (protectionState >> 4) & 0x0f;

        switch (protectionState & 0x0f) {
          case 0x6: // scrambles
            protectionResult ^= 0x80;
            break;
          case 0x9: // scramble
            protectionResult = std::min(num1 + 1, 0xf) << 4;
            break;
          case 0xb: // theend
            protectionResult = std::max(num2 - num1, 0) << 4;
            break;
          case 0xa: // theend
            protectionResult = 0x00;
            break;
          case 0xf: // scrambles
            protectionResult = std::max(num1 - num2, 0) << 4;
            break;
        }
        return;
    }
  }
  else {
    // memory mapped sound filters, not RAM
    sound.wr(Addr, Value);
  }
}

void supercobra::run_frame(void) {
  // Main Z80 @ 3.072 MHz; Sound Z80 @ 1.789 MHz + 2x AY-3-8910
  sound.beginFrame(INST_PER_FRAME);
  for(int i= 0; i < INST_PER_FRAME; i++) {
    selectCpu(0, maps[0]); StepZ80(&cpu[0]); StepZ80(&cpu[0]); StepZ80(&cpu[0]); StepZ80(&cpu[0]);
    selectCpu(1, maps[1]); sound.run(cpu[1]);
  }

  sound.endFrame();

  vblank.publish([this](VideoState &v) {
    memcpy(v.vram, video_ram1, sizeof(v.vram));
    memcpy(v.attr, attribute_ram, sizeof(v.attr));
    memcpy(v.sprite, sprite_ram, sizeof(v.sprite));
    memcpy(v.bullet, bullet_ram, sizeof(v.bullet));
  });

  if(irq_enable[0]) {
    selectCpu(0, maps[0]);
    IntZ80(&cpu[0], INT_NMI);
  }
}


const Logo &supercobra::logo(void) {
  return supercobra_logo;
}

#ifdef LED_PIN
void supercobra::gameLeds(CRGB *leds) {
  static char sub_cnt = 0;
  if(sub_cnt++ == 10) {
    sub_cnt = 0;
    static char tick = 0;
    static char pos = 1;
    static char dir = 1;

    // Outer hazard lights blink red/black
    CRGB hazardColor = (tick % 2 == 0) ? LED_RED : LED_BLACK;
    leds[0] = hazardColor;
    leds[NUM_LEDS - 1] = hazardColor;
    // Inner yellow warning scanner
    for(char c = 1; c < NUM_LEDS - 1; c++) {
      if(c == pos) {
        leds[c] = LED_YELLOW;
      } else {
        leds[c] = LED_BLACK;
      }
    }

    pos += dir;
    if(pos == 1 || pos == NUM_LEDS - 2) {
      dir = -dir;
    }
    tick++;
  }
}

const CRGB supercobra::MENU_LEDS[NUM_LEDS] = {LED_RED, LED_YELLOW, LED_RED, LED_WHITE, LED_RED, LED_YELLOW, LED_RED};
#endif

#endif // GAME_SUPERCOBRA
