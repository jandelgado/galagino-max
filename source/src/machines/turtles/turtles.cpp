#include "../../catalog.h"
#if defined(GAME_AMIDAR) || defined(GAME_TURTLES)

#include "turtles.h"
#include "turtles_logo.h"
#include "turtles_main_rom.h"
#include "turtles_audio_rom.h"
#include "turtles_spritemap.h"
#include "turtles_tilemap.h"
#include "turtles_cmap.h"

// Wait loops of the sound program, as scramble's (pass 48 cycles, read 18 in):
//   0296: ld a,0f; out (40),a; in a,(80); and 80; jr nz,0296
//   02a0: ld a,0f; out (40),a; in a,(80); and 80; jr z,02a0
static const KonamiSound::IdleLoops TURTLES_IDLE = {
  {0x0296, 48, 18, 0x80, KonamiSound::STAY_SET, 0},
  {0x02a0, 48, 18, 0x80, KonamiSound::STAY_CLEAR, 0},
};

turtles::turtles() : turtles(TURTLES_IDLE) {}

turtles::turtles(const KonamiSound::IdleLoops &soundIdle)
  : scramble(soundIdle),
    turtles_audio_rom(turtles_audio_rom_blob),
    turtles_main_rom(turtles_main_rom_blob),
    turtles_spritemap(turtles_spritemap_blob),
    turtles_tilemap(turtles_tilemap_blob) {}

void turtles::start() {
  startBoard(turtles_main_rom.data(), CPU1_ROM_SIZE, turtles_audio_rom.data());

  // rule D7: no first unpack after the emulation task started
  setBoard({turtles_tilemap.data(), turtles_spritemap.data(), turtles_colormap,
            memory + CPU1_VRAM_OFFSET, memory + CPU1_ATTR_OFFSET, COLOR_DIRECT, SCROLL_NONE});
}

// What turtles and amidar start alike: their ROMs, RAM and inputs
void turtles::startBoard(const unsigned char *mainRom, unsigned short mainRomSize,
                         const unsigned char *audioRom) {
  ignoreFireButton = 1;
  game_started = 1;

  mapBoard(mainRom, mainRomSize, audioRom, memory + CPU2_RAM_OFFSET);
  mapRam();
}

// main RAM and video RAM; the attributes, sprites and extra RAM at 0x9800
// share a page with a hole
void turtles::mapRam() {
  maps[0].mapRead(CPU1_RAM_ADDR, CPU1_RAM_ADDR + CPU1_RAM_SIZE - 1, memory + CPU1_RAM_OFFSET);
  maps[0].mapWrite(CPU1_RAM_ADDR, CPU1_RAM_ADDR + CPU1_RAM_SIZE - 1, memory + CPU1_RAM_OFFSET);
  maps[0].mapRead(CPU1_VRAM_ADDR, CPU1_VRAM_ADDR + CPU1_VRAM_SIZE - 1, memory + CPU1_VRAM_OFFSET);
  maps[0].mapWrite(CPU1_VRAM_ADDR, CPU1_VRAM_ADDR + CPU1_VRAM_SIZE - 1, memory + CPU1_VRAM_OFFSET);
}

void turtles::run_frame(void) {
  // Turtles runs ~5% faster than MAME with base INST_PER_FRAME=1250 (display targets
  // 16ms=62.5Hz vs hardware's 60.606Hz). Reduce main CPU iterations to compensate;
  // the sound CPU runs KonamiSound::FRAME_CYCLES whatever the pass count.
  static constexpr int TURTLES_IPF = 1150;
  sound.beginFrame(TURTLES_IPF);
  for(int i = 0; i < TURTLES_IPF; i++) {
    selectCpu(0, maps[0]); StepZ80(&cpu[0]); StepZ80(&cpu[0]); StepZ80(&cpu[0]); StepZ80(&cpu[0]);
    selectCpu(1, maps[1]); sound.run(cpu[1]);
  }
  sound.endFrame();

  if(irq_enable[0]) {
    selectCpu(0, maps[0]);
    IntZ80(&cpu[0], INT_NMI);
  }
}

// main CPU: RAM at 0x9800 and I/O; the audio CPU has nothing to read outside its map
unsigned char turtles::ioRead(unsigned short Addr) {
  if (current_cpu == 0) {
    if (Addr >= CPU1_ATTR_ADDR && Addr < CPU1_ATTR_ADDR + CPU1_ATTR_SIZE)
      return memory[CPU1_ATTR_OFFSET + Addr - CPU1_ATTR_ADDR];

    if (Addr >= CPU1_SPRITE_ADDR && Addr < CPU1_SPRITE_ADDR + CPU1_SPRITE_SIZE)
      return memory[CPU1_SPRITE_OFFSET + Addr - CPU1_SPRITE_ADDR];

    if (Addr >= CPU1_EXTRA1_ADDR && Addr < CPU1_EXTRA1_ADDR + CPU1_EXTRA1_SIZE)
      return memory[CPU1_EXTRA1_OFFSET + Addr - CPU1_EXTRA1_ADDR];

    if (Addr >= CPU1_EXTRA2_ADDR && Addr < CPU1_EXTRA2_ADDR + CPU1_EXTRA2_SIZE)
      return memory[CPU1_EXTRA2_OFFSET + Addr - CPU1_EXTRA2_ADDR];

    unsigned char keymask;
    unsigned char retval;

    // PPI #0 at 0xB000-0xB03F, port selected by bits[5:4] of address
    if (Addr >= 0xB000 && Addr < 0xB040) {
      unsigned char port = (Addr >> 4) & 3;
      keymask = input->buttons_get();
      if(ignoreFireButton && !(keymask & BUTTON_START))
        ignoreFireButton = 0;
      switch (port) {
        case 0: // Port A = IN0: Coin1=b7, Coin2=b6, Left=b5, Right=b4, Fire=b3
          retval = TURTLES_IN0_VALUE;
          if (keymask & BUTTON_COIN)  retval &= ~0x80;
          if (keymask & BUTTON_LEFT)  retval &= ~0x20;
          if (keymask & BUTTON_RIGHT) retval &= ~0x10;
          if (keymask & BUTTON_FIRE)  retval &= ~0x08;
          return retval;
        case 1: // Port B = IN1: Start1=b7, Start2=b6, lives=b1:0
          retval = TURTLES_IN1_VALUE;
          if (!ignoreFireButton && (keymask & BUTTON_START)) retval &= ~0x80;
          return retval;
        case 2: // Port C = IN2: Down=b6, Up=b4
          retval = TURTLES_IN2_VALUE;
          if (keymask & BUTTON_DOWN) retval &= ~0x40;
          if (keymask & BUTTON_UP)   retval &= ~0x10;
          return retval;
        default:
          return 0xFF;
      }
    }

    // PPI #1 at 0xB800-0xB83F (sound side - read returns 0xFF)
    if (Addr >= 0xB800 && Addr < 0xB840)
      return 0xFF;

    if (Addr == 0xA800) // watchdog
      return 0xFF;
  }
  return 0xFF;
}

void turtles::ioWrite(unsigned short Addr, unsigned char Value) {
  if (current_cpu == 0) {
    if (Addr >= CPU1_ATTR_ADDR && Addr < CPU1_ATTR_ADDR + CPU1_ATTR_SIZE) {
      memory[CPU1_ATTR_OFFSET + Addr - CPU1_ATTR_ADDR] = Value;
      return;
    }
    if (Addr >= CPU1_SPRITE_ADDR && Addr < CPU1_SPRITE_ADDR + CPU1_SPRITE_SIZE) {
      memory[CPU1_SPRITE_OFFSET + Addr - CPU1_SPRITE_ADDR] = Value;
      return;
    }
    if (Addr >= CPU1_EXTRA1_ADDR && Addr < CPU1_EXTRA1_ADDR + CPU1_EXTRA1_SIZE) {
      memory[CPU1_EXTRA1_OFFSET + Addr - CPU1_EXTRA1_ADDR] = Value;
      return;
    }
    if (Addr >= CPU1_EXTRA2_ADDR && Addr < CPU1_EXTRA2_ADDR + CPU1_EXTRA2_SIZE) {
      memory[CPU1_EXTRA2_OFFSET + Addr - CPU1_EXTRA2_ADDR] = Value;
      return;
    }

    // Control registers
    if (Addr == 0xA000) { bg_r = Value & 1; return; }
    if (Addr == 0xA008) { irq_enable[0] = Value & 1; return; }
    if (Addr == 0xA020) { bg_g = Value & 1; return; }
    if (Addr == 0xA028) { bg_b = Value & 1; return; }
    if (Addr >= 0xA000 && Addr < 0xA040) return; // flip, coin (ignored)

    // PPI #0 at 0xB000-0xB03F (inputs - writes to control register only)
    if (Addr >= 0xB000 && Addr < 0xB040) return;

    // PPI #1 at 0xB800-0xB83F (sound)
    if (Addr >= 0xB800 && Addr < 0xB840) {
      unsigned char port = (Addr >> 4) & 3;
      switch (port) {
        case 0: // Port A = sound latch
          sound.latch(Value);
          return;
        case 1: // Port B = IRQ trigger to audio CPU
          sound.irq(Value & 0x08);
          return;
        default:
          return;
      }
    }
  }
  else {
    // audio CPU: RC filter select
    sound.wr(Addr, Value);
  }
}

void turtles::prepare_frame(void) {
  scanSprites(memory + CPU1_SPRITE_OFFSET);
}

void turtles::render_row(short row) {
  if (row <= 1 || row >= 34) return;

  if (bg_r || bg_g || bg_b) {
    unsigned char r = bg_r ? 0x55 : 0;
    unsigned char g = bg_g ? 0x47 : 0;
    unsigned char b = bg_b ? 0x55 : 0;
    unsigned short c = ((r & 0xF8) << 8) | ((g & 0xFC) << 3) | (b >> 3);
    unsigned short color = (c >> 8) | (c << 8); // byte-swap per SPI
    for (int i = 0; i < 224 * 8; i++) frame_buffer[i] = color;
  }

  drawTiles(row);
  drawSprites(row);
}

const Logo &turtles::logo(void) {
  return turtles_logo;
}

#ifdef LED_PIN
void turtles::gameLeds(CRGB *leds) {
  static constexpr LedDotFx DOT = {13, LedPath::WRAP, LED_YELLOW, LED_BLACK,
                                   {LED_GREEN, LED_BLACK, LED_GREEN, LED_BLACK,
                                    LED_GREEN, LED_BLACK, LED_GREEN}};
  ledDot(leds, led_state, DOT);
}

const CRGB turtles::MENU_LEDS[NUM_LEDS] = {LED_GREEN, LED_YELLOW, LED_GREEN, LED_WHITE, LED_GREEN, LED_YELLOW, LED_GREEN};
#endif

#endif // turtles games
