#include "../../catalog.h"
#if defined(GAME_AMIDAR) || defined(GAME_SCRAMBLE) || defined(GAME_SUPERCOBRA) || \
    defined(GAME_TURTLES)

#include "scramble.h"
#include <algorithm>
#include "scramble_logo.h"
#include "scramble_main_rom.h"
#include "scramble_audio_rom.h"
#include "scramble_spritemap.h"
#include "scramble_tilemap.h"
#include "scramble_cmap.h"

// AY 0 at I/O 0x10 / 0x20, AY 1 (latch, timer) at 0x40 / 0x80; RC filter
// select at 0x9000; 1 KB RAM mirrored over 0x8000-0x8fff; IRQ on the falling
// edge of bit 3 of PPI1 port B.
static const KonamiSound::Layout SCRAMBLE_SOUND = {
  KonamiSound::BUS_IO, 2, 1, {{0x10, 0x20}, {0x40, 0x80}},
  0x8000, 0x0400, 0x8fff, 0x9000, 0x9fff, KonamiSound::IRQ_FALLING,
  KonamiSound::TIMER_GALAXIAN, 1789772, 9
};

// Wait loops of the sound program for the next timer tick on port B:
//   02b3: ld a,0f; out (40),a; in a,(80); and 80; jr nz,02b3
//   02bd: ld a,0f; out (40),a; in a,(80); and 80; jr z,02bd
// A pass takes 48 cycles, the read comes 18 cycles in.
static const KonamiSound::IdleLoops SCRAMBLE_IDLE = {
  {0x02b3, 48, 18, 0x80, KonamiSound::STAY_SET, 0},
  {0x02bd, 48, 18, 0x80, KonamiSound::STAY_CLEAR, 0},
};

scramble::scramble() : scramble(SCRAMBLE_IDLE) {}

scramble::scramble(const KonamiSound::IdleLoops &soundIdle)
  : scramble_audio_rom(scramble_audio_rom_blob),
    scramble_main_rom(scramble_main_rom_blob),
    scramble_spritemap(scramble_spritemap_blob),
    scramble_tilemap(scramble_tilemap_blob),
    sound(SCRAMBLE_SOUND, soundIdle) {}

void scramble::start() {
  stars.init();
  ignoreFireButton = 1;

  mapBoard(scramble_main_rom.data(), CPU1_ROM_SIZE, scramble_audio_rom.data(), cpu2_ram);
  // main RAM, video RAM and the video RAM's mirror at 0x4c00
  static const uint16_t VRAM_MIRROR = CPU1_VRAM_ADDR + CPU1_VRAM_SIZE;
  maps[0].mapRead(CPU1_RAM_ADDR, CPU1_VRAM_ADDR - 1, cpu_ram);
  maps[0].mapWrite(CPU1_RAM_ADDR, CPU1_VRAM_ADDR - 1, cpu_ram);
  maps[0].mapRead(CPU1_VRAM_ADDR, VRAM_MIRROR - 1, video_ram);
  maps[0].mapWrite(CPU1_VRAM_ADDR, VRAM_MIRROR - 1, video_ram);
  maps[0].mapRead(VRAM_MIRROR, VRAM_MIRROR + CPU1_VRAM_SIZE - 1, video_ram);
  maps[0].mapWrite(VRAM_MIRROR, VRAM_MIRROR + CPU1_VRAM_SIZE - 1, video_ram);

  // rule D7: no first unpack after the emulation task started
  setBoard({scramble_tilemap.data(), scramble_spritemap.data(), scramble_colormap, video.vram,
            video.attr, COLOR_DIRECT, SCROLL_PLAIN});
}

void scramble::init(Input *input, unsigned short *framebuffer, sprite_S *spritebuffer, unsigned char *memorybuffer) {
  machineBase::init(input, framebuffer, spritebuffer, memorybuffer);

  cpu_ram       = memory + CPU1_RAM_OFFSET;
  video_ram     = memory + CPU1_VRAM_OFFSET;
  attribute_ram = memory + CPU1_ATTR_OFFSET;
  sprite_ram    = memory + CPU1_SPRITE_OFFSET;
  bullet_ram    = memory + CPU1_BULLET_OFFSET;
  cpu_ram2      = memory + CPU1_RAM2_OFFSET;
  obj_ram       = memory + CPU1_OBJRAM_OFFSET;
  cpu2_ram      = memory + CPU2_RAM_OFFSET;
}

// What every board of the family maps, replacing what was mapped before:
// both CPUs' ROM at 0x0000 and the audio CPU's 4 KB RAM at 0x8000. A board
// adds its main RAM; the 256 bytes of object RAM stay with ioRead / ioWrite.
void scramble::mapBoard(const unsigned char *mainRom, unsigned short mainRomSize,
                        const unsigned char *audioRom, unsigned char *audioRam) {
  maps[0].unmap(0x0000, 0xffff);
  maps[1].unmap(0x0000, 0xffff);
  maps[0].mapRead(0x0000, mainRomSize - 1, mainRom);
  sound.attach(audioRom, CPU2_ROM_SIZE, audioRam);
  sound.mapMemory(maps[1]);
  selectCpu(0, maps[0]);
}

// main CPU: object RAM and I/O; the audio CPU has nothing to read outside its map
unsigned char scramble::ioRead(unsigned short Addr) {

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

    unsigned int  keymask;
    unsigned char retval;
    unsigned char bit;

    switch (Addr) {
      case 0x7000: // Watchdog
      case 0x7800:
        return 0xff;
      case 0x8100: // PPI0 - Port A - IN0
      case 0x8110:
        keymask = input->buttons_get();
        retval = SCRAMBLE_IN0_VALUE;

        if(keymask & BUTTON_COIN)  retval &= ~0x80;
        if(keymask & BUTTON_LEFT)  retval &= ~0x20;
        if(keymask & BUTTON_RIGHT) retval &= ~0x10;

        if(ignoreFireButton && !(keymask & BUTTON_FIRE) && !(keymask & BUTTON_START))
          ignoreFireButton = 0;

        // laser: FIRE (controller A/X/L1), bomb: START or B (controller Y/R1)
        if(!ignoreFireButton && (keymask & (BUTTON_FIRE | BUTTON_A | BUTTON_X | BUTTON_L1)))  retval &= ~0x08;
        if(!ignoreFireButton && (keymask & (BUTTON_START | BUTTON_B | BUTTON_Y | BUTTON_R1))) retval &= ~0x02;
        return retval;
      case 0x8101: // PPI0 - Port B
      case 0x8111:
        retval = SCRAMBLE_IN1_VALUE;
        keymask = input->buttons_get();

        if(!ignoreFireButton && (keymask & BUTTON_START)) retval &= ~0x80;
        return retval;
      case 0x8102: // PPI0 - Port C
      case 0x8112:
        bit = (protectionResult >> 7) & 1;
        retval = bit ? SCRAMBLE_IN2_VALUE1 : SCRAMBLE_IN2_VALUE0;
        keymask = input->buttons_get();

        if(keymask & BUTTON_DOWN)  retval &= ~0x40;
        if(keymask & BUTTON_UP)    retval &= ~0x10;
        return retval;
      case 0x8200: // PPI1 - Port A
      case 0x8201: // PPI1 - Port B
        return 0xff;
      case 0x8202: // PPI1 - Port C
        return protectionResult;
      case 0x9103:
      case 0x9212:
        return 0xff;
    }

  }

  return 0xff;
}

void scramble::ioWrite(unsigned short Addr, unsigned char Value) {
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
      case 0x6801: // NMI
        irq_enable[0] = Value & 1;
        return;
      case 0x6802: // Coin counter
        return;
      case 0x6803: // Blue background
        background_enable = Value & 1;
        game_started = 1;
        return;
      case 0x6804: // Stars enable
        stars_enabled = Value & 1;
        return;
      case 0x6805: // Atlantis
      case 0x6806: // Flip Screen X
      case 0x6807: // Flip Screen Y
      case 0x7005: // NOP
      case 0x8100: // PPI0 - Port A
      case 0x8101: // PPI0 - Port B
      case 0x8102: // PPI0 - Port C
      case 0x8103: // PPI0 - Control Register
      case 0x8203: // PPI1 - Control Register
        return;
      case 0x8200: // PPI1 - Port A goes to AY
        sound.latch(Value);
        return;
      case 0x8201: // PPI1 - Port B
        sound.irq(Value & 0x08);
        return;
      case 0x8202: // PPI1 - Port C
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

unsigned char scramble::inZ80(unsigned short Port) {
  return sound.in(Port & 0xff);
}

void scramble::outZ80(unsigned short Port, unsigned char Value) {
  sound.out(Port & 0xff, Value);
}

void scramble::run_frame(void) {
  // Main Z80 @ 3.072 MHz; Sound Z80 @ 1.789 MHz + 2x AY-3-8910
  sound.beginFrame(INST_PER_FRAME);
  for(int i= 0; i < INST_PER_FRAME; i++) {
    selectCpu(0, maps[0]); StepZ80(&cpu[0]); StepZ80(&cpu[0]); StepZ80(&cpu[0]); StepZ80(&cpu[0]);
    selectCpu(1, maps[1]); sound.run(cpu[1]);
  }

  sound.endFrame();

  vblank.publish([this](VideoState &v) {
    memcpy(v.vram, video_ram, sizeof(v.vram));
    memcpy(v.attr, attribute_ram, sizeof(v.attr));
    memcpy(v.sprite, sprite_ram, sizeof(v.sprite));
    memcpy(v.bullet, bullet_ram, sizeof(v.bullet));
  });

  if(irq_enable[0]) {
    selectCpu(0, maps[0]);
    IntZ80(&cpu[0], INT_NMI);
  }
}


void scramble::prepare_frame(void) {
  vblank.read(video);
  scanSprites(video.sprite);
  scanBullets(video.bullet, BULLET_Y);
}

void scramble::render_row(short row) {
  if(row <= 1 || row >= 34) return;

  // MAME scramble_draw_background: blue (0, 0, 0x56), 390 ohm resistor
  if (background_enable) {
    static const unsigned short BLUE = 0x0a00;  // byte-swapped RGB565
    for (int i = 0; i < 224 * 8; i++) frame_buffer[i] = BLUE;
  }

  if(stars_enabled) {
    if (row == 2) {
      stars_frame_counter++;

      if ((stars_frame_counter % 60) == 0) {
        stars_index = 2 + ((stars_frame_counter / 60) % 4);
      }
    }
    stars.drawEvery(rowStrip(row), stars_index);
  }

  drawTiles(row);
  drawSprites(row);

  // all bullets yellow, 2 lines (the slot index varies, 7 is no missile)
  drawBullets(row, DOTS);
}

const Logo &scramble::logo(void) {
  return scramble_logo;
}

#ifdef LED_PIN
void scramble::gameLeds(CRGB *leds) {
  static constexpr LedDotFx DOT = {13, LedPath::WRAP_TRAIL, LED_WHITE, LED_CYAN,
                                   {LED_BLUE, LED_BLACK, LED_BLUE, LED_BLACK,
                                    LED_BLUE, LED_BLACK, LED_BLUE}};
  ledDot(leds, led_state, DOT);
}

const CRGB scramble::MENU_LEDS[NUM_LEDS] = {LED_GREEN, LED_CYAN, LED_BLUE, LED_WHITE, LED_BLUE, LED_CYAN, LED_GREEN};
#endif

#endif // scramble games
