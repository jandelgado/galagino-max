#include "../../catalog.h"
#ifdef GAME_PENGO

#include "pengo.h"
#include "pengo_rom.h"
#include "pengo_tiles.h"
#include "pengo_spritemap.h"
#include "pengo_colormap.h"
#include "pengo_wavetable.h"
#include "../../emulation/blit.h"

// render strip width (renderWidth())
static const int16_t PENGO_STRIP_W = 224;

pengo::pengo()
  : pengo_colormap(pengo_colormap_blob),
    pengo_rom(pengo_rom_blob),
    pengo_sprites(pengo_sprites_blob),
    pengo_tiles(pengo_tiles_blob) { }

void pengo::start(void) {
  // 32 KB ROM at 0x0000, RAM at 0x8000
  map.mapRead(0x0000, 0x7fff, pengo_rom.data());
  map.mapRead(0x8000, 0x8fff, memory);
  map.mapWrite(0x8000, 0x8fff, memory);
  selectCpu(0, map);

  // rule D7: no first unpack after the emulation task started
  pengo_colormap.data();
  pengo_tiles.data();
  pengo_sprites.data();
}

// 0x9000: DIP switches and inputs (RAM and ROM: see the map in start())
unsigned char pengo::ioRead(unsigned short Addr) {
  if (Addr >= 0x9000) {
    unsigned char keymask;
    unsigned char retval = 0xFF;
    switch(Addr) {
      case 0x9000: return PENGO_DSW1;

      case 0x9040: return PENGO_DSW0 | (input->demoSoundsOff() ? PENGO_DIP_DEMOSOUNDS_OFF : PENGO_DIP_DEMOSOUNDS_ON);
 
      case 0x9080: // IN1
        keymask = input->buttons_get();
        if(keymask & BUTTON_START) retval &= ~0x20;
        return retval;

      case 0x90C0: // IN0
        keymask = input->buttons_get();
        if(keymask & BUTTON_UP)    retval &= ~0x01;
        if(keymask & BUTTON_DOWN)  retval &= ~0x02;
        if(keymask & BUTTON_LEFT)  retval &= ~0x04;
        if(keymask & BUTTON_RIGHT) retval &= ~0x08;
        if(keymask & BUTTON_FIRE)  retval &= ~0x80;
        if(keymask & BUTTON_COIN && !coinBackup) {
          coinFrameCounter = 2;
          coinBackup = 1;
        }
        
        //coin pulse for min 2 and max 9 frames...
        if (coinFrameCounter > 0) {
          retval &= ~0x10; 
        }
        else {
          if ((keymask & BUTTON_COIN) == 0)
            coinBackup = 0;
        }
        return retval;
    }
  }
  return 0xFF;
}

void pengo::ioWrite(unsigned short Addr, unsigned char Value) {
  // Audio
  if (Addr >= 0x9000 && Addr <= 0x901F) {
    if (soundregs[Addr - 0x9000] != Value & 0x0f) {
      soundregs[Addr - 0x9000] = Value & 0x0f;
    }
    return;
  }

  // --- CORREZIONE COORDINATE SPRITE ---
  // Scrivi nell'array separato, come fa namco.h
  // L'indirizzo base è 0x9020, non 0x9022.
  if (Addr >= 0x9020 && Addr <= 0x902F) {
    sprite_coords[Addr & 0x0F] = Value;
    return;
  }

  // Latch Hardware
  if (Addr >= 0x9040 && Addr <= 0x9047) {
    unsigned char latch_bit = Addr & 7;
    unsigned char data = Value & 1;
    switch(latch_bit) {
      case 0: irq_enable[0] = data; break;
      case 1: /* Sound Enable */ break;
      case 2: palette_bank = data; break;
      case 3: flipscreen = data; break;
      case 4: /* Coin Counter */ break;
      case 5: /* Coin Counter */ break;
      case 6: colortable_bank = data; break;
      case 7: gfx_bank = data; break;
    }
    return;
  }

  // Watchdog
  if (Addr == 0x9070)
    return;
} 

void pengo::run_frame(void) {
  for(int i=0;i<INST_PER_FRAME;i++) {
    StepZ80(cpu); StepZ80(cpu); StepZ80(cpu); StepZ80(cpu);
  }

  if(irq_enable[0]) {
    IntZ80(cpu, INT_RST38); 
  }

  if (coinFrameCounter > 0)
    coinFrameCounter--;

  if (!game_started)
    game_started = 1; 
}

void pengo::prepare_frame(void) {
  active_sprites = 0;

  // all 8 sprites in MAME's draw order (pacman_state::draw_sprites):
  // slot 7 first, slot 0 last, on top
  for (int idx = 7; idx >= 0; idx--) {
    const unsigned char *attr = &memory[SPRITERAM_BASE + 2 * idx];
    const unsigned char sy_hw = sprite_coords[2 * idx];
    const unsigned char sx_hw = sprite_coords[2 * idx + 1];

    struct sprite_S spr;
    spr.code = attr[0] >> 2;
    spr.color = attr[1] & 0x1F;
    // Bit 0 flips the rows, bit 1 the pixels of a row. The sprite rows
    // hold the leftmost panel pixel in the low bits (as the cells blit
    // draws), so the flags go to blit unchanged.
    spr.flags = attr[0] & 3;

    // Panel x: MAME draws the sprite at native y = sy_hw - 31; ROT90 puts
    // its left panel column at 223 - (y + 15) = 239 - sy_hw, as pacman.
    spr.x = 239 - sy_hw;

    // Panel y: native x = 272 - sx_hw
    spr.y = 272 - sx_hw;

    // Flip screen (cocktail): MAME flips only the tilemap, the game writes
    // the sprites for the turned screen. We never turn the tiles, so turn
    // the sprites back: mirror over the 224 x 288 panel, both flips.
    if (flipscreen) {
      spr.x = 224 - 16 - spr.x;
      spr.y = 288 - 16 - spr.y;
      spr.flags ^= 3;
    }

    sprite[active_sprites++] = spr;
  }
}

// render one of 36 tile rows (8 x 224 pixel lines)
void pengo::render_row(short row) {
  const blit::Strip strip = {frame_buffer, PENGO_STRIP_W, (int16_t)(8 * row)};
  // the gfx bank selects tiles 256-511; color group = 5 bits color RAM +
  // color table bank << 5 (MAME pacman_get_tile_info), the palette bank
  // its table
  const unsigned short (*tiles)[8] = pengo_tiles.data() + (gfx_bank << 8);
  const unsigned short (*groups)[4] = pengo_colormap.data()[palette_bank] + (colortable_bank << 5);

  // tiles fill the strip's 8 lines, all pens: rows() without draw()'s clip
  for (int col = 0; col < 28; col++) {
    const unsigned short addr = tileaddr[row][col];
    const blit::Cells<uint16_t> tile = {tiles[memory[VIDEORAM_BASE + addr]], 8, 8};
    blit::rows(strip, tile, 8 * col, 0, 0, 8, FLIP_NONE, groups[memory[COLORRAM_BASE + addr] & 0x1F],
               blit::ALL);
  }

  // MAME clips the sprites to native x 16-271 = panel rows 2-33 and draws
  // each one again 256 lines further (wraparound)
  if (row < 2 || row >= 34) {
    return;
  }
  const int wrap = flipscreen ? 256 : -256;
  for (unsigned char s = 0; s < active_sprites; s++) {
    const int y = sprite[s].y;
    // sprite lines y .. y + 15 in this strip
    if (y < 8 * (row + 1) && y + 16 > 8 * row) {
      blit_sprite(strip, s, y);
    }
    if (y + wrap < 8 * (row + 1) && y + wrap + 16 > 8 * row) {
      blit_sprite(strip, s, y + wrap);
    }
  }
}

void pengo::blit_sprite(const blit::Strip &strip, unsigned char s, int y) {
  // uint32_t[16] rows of 16 pixels = the same bytes as 2bpp cells
  const blit::Cells<uint16_t> spr = {(const uint16_t *)pengo_sprites[gfx_bank][sprite[s].code], 16, 16};
  // as the tiles: 5 bits of color (MAME draw_sprites)
  const uint16_t *colors = pengo_colormap[palette_bank][(colortable_bank << 5) | sprite[s].color];

  // black pens are transparent (MAME transmask: color table entry 0)
  blit::draw(strip, spr, sprite[s].x, y, sprite[s].flags & 3, colors,
             blit::opaqueByColor(colors, 4));
}

const NamcoWave *pengo::waveTable() {
  return pengo_wavetable;
}

const Logo &pengo::logo(void) {
  return pengo_logo;
}

#endif // GAME_PENGO
