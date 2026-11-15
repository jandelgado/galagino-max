#include "../../catalog.h"
#ifdef GAME_MOONCRESTA

#include "mooncresta.h"
#include "mooncresta_rom.h"
#include "mooncresta_tilemap.h"
#include "mooncresta_spritemap.h"
#include "mooncresta_cmap.h"
#include "../../emulation/input.h"

mooncresta::mooncresta()
  : mooncresta_rom(mooncresta_rom_blob),
    mooncresta_spritemap(mooncresta_spritemap_blob),
    mooncresta_tilemap(mooncresta_tilemap_blob) {}

void mooncresta::start() {
  stars.init();

  rom_ptr = mooncresta_rom.data();

  // rule D7: no first unpack after the emulation task started
  setBoard({mooncresta_tilemap.data(), mooncresta_spritemap.data(), mooncresta_colormap,
            memory + MC_OFF_VIDEORAM, memory + MC_OFF_SPRITERAM, COLOR_DIRECT, SCROLL_PLAIN});

  // ROM, work and video RAM; sprite RAM (256 bytes) and I/O stay with
  // ioRead / ioWrite
  map.mapRead(0x0000, 0x3fff, rom_ptr);
  map.mapRead(MC_BASE_WORKRAM, MC_BASE_WORKRAM + 0x03ff, memory + MC_OFF_WORKRAM);
  map.mapWrite(MC_BASE_WORKRAM, MC_BASE_WORKRAM + 0x03ff, memory + MC_OFF_WORKRAM);
  map.mapRead(MC_BASE_VIDEORAM, MC_BASE_VIDEORAM + 0x03ff, memory + MC_OFF_VIDEORAM);
  map.mapWrite(MC_BASE_VIDEORAM, MC_BASE_VIDEORAM + 0x03ff, memory + MC_OFF_VIDEORAM);
  selectCpu(0, map);
}

unsigned char mooncresta::ioRead(unsigned short Addr) {
  if (Addr >= MC_BASE_SPRITERAM && Addr <= MC_BASE_SPRITERAM + 0x00ff)
    return memory[Addr - MC_BASE_SPRITERAM + MC_OFF_SPRITERAM];

  if (Addr == MC_IN0) {
    unsigned char keymask = input->buttons_get();
    unsigned char retval = MOONCRESTA_DIP_IN0;
    if(keymask & BUTTON_COIN)   retval |= 0x01;
    if(keymask & BUTTON_LEFT)   retval |= 0x04;
    if(keymask & BUTTON_RIGHT)  retval |= 0x08;
    if(keymask & BUTTON_FIRE)   retval |= 0x10;
    return retval;
  }

  if (Addr == MC_IN1) {
    unsigned char keymask = input->buttons_get();
    unsigned char retval = MOONCRESTA_DIP_IN1;
    if(keymask & BUTTON_START)  retval |= 0x01;
    return retval;
  }

  if (Addr == MC_IN2) {
    game_started = 1;
    return MOONCRESTA_DIP_IN2;
  }

  if (Addr == 0xb800) {
    return 0xff;
  }

  //printf("rdZ80: 0x%04x\n", Addr);
  return 0x00;
}

void mooncresta::ioWrite(unsigned short Addr, unsigned char Value) {

  if(Addr >= MC_BASE_SPRITERAM && Addr <= MC_BASE_SPRITERAM + 0xff) {
    memory[(Addr & 0xf8ff) - MC_BASE_SPRITERAM + MC_OFF_SPRITERAM] = Value;
    return;
  }

  switch (Addr) {
    case 0xa000:
    case 0xa001:
    case 0xa002:
      gfx_bank[Addr - 0xa000] = Value;
      //printf("gfx: Addr=0x%04x Value=0x%02x\n", Addr, Value);
      return;
    case 0xa004:
    case 0xa005:
    case 0xa006:
    case 0xa007:
      // 0xa004-0xa007: LFO DAC bits (4-bit value for background march sound)
      soundregs[1 + (Addr & 0x03)] = Value & 1;  // soundregs[1-4] = LFO DAC bits
      return;
    case 0xa800:
    case 0xa801:
    case 0xa802:
    case 0xa803:
    case 0xa804:
    case 0xa805:
    case 0xa806:
    case 0xa807:
      // 0xa800-0xa807: sound latches (bit 0 only)
      // FS1,FS2,FS3,HIT,n/c,FIRE,VOL1,VOL2
      soundregs[8 + (Addr & 0x07)] = Value & 1;
      return;
    case 0xb000:
      irq_enable[0] = Value & 1;  // NMI enable at 0xb000
      return;
    case 0xb004:
      stars_enabled = Value & 1;  // stars enable at 0xb004
      return;
    case 0xb006:
      // galaxian_flip_screen_x_w
      return;
    case 0xb007:
      // galaxian_flip_screen_y_w
      return;
    case 0xb800:
      // 0xb800: pitch register for VCO (tone frequency, always active)
      soundregs[0] = Value;
      return;
  }

  //printf("wrZ80: 0x%04x=0x%02x\n", Addr, Value);
}

void mooncresta::run_frame(void) {
  for(int i = 0; i < INST_PER_FRAME + 312; i++) { //+ 312 to run ~ speed as MAME????
    StepZ80(&cpu[0]); StepZ80(&cpu[0]); StepZ80(&cpu[0]); StepZ80(&cpu[0]);
  }

  if(irq_enable[0]) {
    IntZ80(&cpu[0], INT_NMI);
  }
}

void mooncresta::prepare_frame(void) {
  scanSprites(memory + MC_OFF_SPRITERAM + 0x0040);
  scanBullets(memory + MC_OFF_SPRITERAM + 0x0060, BULLET_Y);

  // gfx bank: sprite codes 0x20-0x2f and tile codes 0x80-0xbf move to the
  // extra graphics
  if (!gfx_bank[2]) {
    setTileBank(0);
    return;
  }
  setTileBank((gfx_bank[0] << 6) | (gfx_bank[1] << 7) | 0x0100);
  for (unsigned char s = 0; s < active_sprites; s++) {
    if ((sprite[s].code & 0x30) == 0x20) {
      sprite[s].code = (sprite[s].code & 0x0f) | (gfx_bank[0] << 4) | gfx_bank[1] << 5 | 0x40;
    }
  }
}

void mooncresta::render_row(short row) {
  if(row <= 1 || row >= 34) return;

  // Draw stars BEFORE tiles (stars are background, tiles overwrite)
  if(stars_enabled) {
    if (row == 2)
      star_scroll_offset = (star_scroll_offset + 1) % 288;

    if (row % 2)
      stars_toggle ^= 1;

    if (stars_toggle) {
      stars.drawScrolled(rowStrip(row), star_scroll_offset);
    }
  }

  drawTiles(row);
  drawSprites(row);
  drawBullets(row, SHELLS);
}

const Logo &mooncresta::logo(void) {
  return mooncresta_logo;
}

#ifdef LED_PIN
void mooncresta::gameLeds(CRGB *leds) {
  static constexpr LedDotFx DOT = {33, LedPath::BOUNCE, LED_YELLOW, LED_BLACK,
                                   {LED_BLUE, LED_BLUE, LED_BLUE, LED_BLUE,
                                    LED_BLUE, LED_BLUE, LED_BLUE}};
  ledDot(leds, led_state, DOT);
}

const CRGB mooncresta::MENU_LEDS[NUM_LEDS] = {LED_YELLOW, LED_BLUE, LED_GREEN, LED_WHITE, LED_GREEN, LED_BLUE, LED_YELLOW};
#endif


#endif // GAME_MOONCRESTA
