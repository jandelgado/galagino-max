#include "../../catalog.h"
#ifdef GAME_DKONGJR

#include "dkongjr.h"
#include "dkongjr_rom1.h"
#include "dkongjr_rom2.h"
#include "dkongjr_tilemap.h"
#include "dkongjr_spritemap.h"
#include "dkongjr_cmap.h"
#include "../../emulation/blit.h"

// render strip width (renderWidth())
static const int16_t DKONGJR_STRIP_W = 224;

dkongjr::dkongjr()
  : dkongjr_colormap(dkongjr_colormap_blob),
    dkongjr_rom1(dkongjr_rom1_blob),
    dkongjr_rom2(dkongjr_rom2_blob),
    dkongjr_sprites(dkongjr_sprites_blob),
    dkongjr_tilemap(dkongjr_tilemap_blob) { }

void dkongjr::reset() {
  dkong::reset();
  p2_in = P2_INPUTS;
}

// inputs replace the latch bits, like MAME's latch8 read callbacks
unsigned char dkongjr::rdI8048_port(struct i8048_state_S *state, unsigned char port) {
  if (port != 2) return 0;
  return (state->p2_state & ~P2_INPUTS) | p2_in;
}

// main board latch bit -> active low sound CPU input
static unsigned char p2_line(unsigned char in, unsigned char bit, unsigned char value) {
  return (value & 1) ? (in & ~bit) : (in | bit);
}

unsigned char dkongjr::rdI8048_xdm(struct i8048_state_S *state, unsigned char addr) {
  if(state->p2_state & 0x40)
    return dkong_sfx_index;

  return sound_rom[2048 + addr + 256 * (state->p2_state & 7)];
}

void dkongjr::start(void) {
  static const uint16_t ROM_SIZE = 0x6000;

  rom_ptr = dkongjr_rom1.data();
  mapBoard(rom_ptr, ROM_SIZE);

  attachSoundRom(dkongjr_rom2.data());

  // rule D7: no first unpack after the emulation task started
  dkongjr_colormap.data();
  dkongjr_tilemap.data();
  dkongjr_sprites.data();
}

unsigned char dkongjr::ioRead(unsigned short Addr) {
  // --- Registri di Input ---
  // IN0: Controlli Giocatore 1 (Joystick + Salto)
  if (Addr == 0x7c00) {
    // Ottiene una maschera dei tasti premuti
    unsigned char retval = 0x00;
    unsigned char keymask = input->buttons_get();

    if (keymask & BUTTON_RIGHT) retval |= 0x01;
    if (keymask & BUTTON_LEFT)  retval |= 0x02;
    if (keymask & BUTTON_UP)    retval |= 0x04;
    if (keymask & BUTTON_DOWN)  retval |= 0x08;
    if (keymask & BUTTON_FIRE)  retval |= 0x10;
    return retval;
  }

  // IN1: Controlli Giocatore 2 (per modalità cocktail)
  if (Addr == 0x7c80) {
    // In una implementazione per un solo giocatore, questo può restituire 0
    return 0x00;
  }

  if (Addr == 0x7d00) {
    // Ottiene una maschera dei tasti premuti
    unsigned char retval = 0x00;
    unsigned char keymask = input->buttons_get();
    if (keymask & BUTTON_START) retval |= 0x04; // P1 Start
    if (keymask & BUTTON_COIN)  retval |= 0x80; // Coin
    return retval;
  }

  if (Addr == 0x7d80) {
    return DKONG_DIP;
  }

  // Indirizzo non mappato
  return 0xff;
}

void dkongjr::ioWrite(unsigned short Addr, unsigned char Value) {
  // Ignora scritture ai registri DMA (semplificazione)
  if ((Addr >= 0x7800) && (Addr <= 0x780f)) {
    return;
  }

  // 7C00: dkongjr_sh_tuneselect_w
  if (Addr == 0x7c00) {
    dkong_sfx_index = Value; // Imposta il suono/musica da riprodurre
    return;
  }

  // 7C80: GFX Bank select
  if (Addr == 0x7c80) {
    gfx_bank = Value & 1;
    return;
  }

  // { 0x7d00, 0x7d00, dkongjr_sh_climb_w },
  // { 0x7d01, 0x7d01, dkongjr_sh_jump_w  },
  // { 0x7d02, 0x7d02, dkongjr_sh_land_w  },
  // use Dkong sounds here to save flash memory, so the original DkongJr sounds are different...
  if ((Addr >= 0x7d00) && (Addr <= 0x7d02) && Value) {
    trigger_sound(Addr & 7);
    return;
  }

  // { 0x7d03, 0x7d03, dkongjr_sh_roar_w  },
  if (Addr == 0x7d03) {
    p2_in = p2_line(p2_in, P2_ROAR, Value);
    return;
  }

  // { 0x7d04, 0x7d04, dkong_sh_sound4_w },
  if (Addr == 0x7d04) {
    cpu_8048.T1 = !(Value & 1);
    return;
  }

  // { 0x7d05, 0x7d05, dkong_sh_sound5_w },
  if (Addr == 0x7d05) {
	  cpu_8048.T0 = !(Value & 1);
    return;
  }
  	
  // { 0x7d06, 0x7d06, dkongjr_sh_snapjaw_w },
  if (Addr == 0x7d06) {
    p2_in = p2_line(p2_in, P2_SNAPJAW, Value);
    return;
  }

  // { 0x7d07, 0x7d07, dkongjr_sh_walk_w },	/* controls pitch of the walk/climb? */
  if ((Addr == 0x7d07) && Value) {
    return;
  }

  // Latch per controlli hardware (7D80 - 7D87)
  if ((Addr >= 0x7d80) && (Addr <= 0x7d87)) {
    unsigned char latch_addr = Addr & 0x07;
    unsigned char bit_val = Value & 1;
    static char bit_val_last = 0;

    switch(latch_addr) {
      case 0: // 7D80: Death sound
        cpu_8048.notINT = !bit_val;
        break;
      case 1: // 7D81: Fall sound
        if (bit_val && !bit_val_last)
          trigger_sound(4);

        bit_val_last = bit_val;
        break;
      case 2: // 7D82: Flip screen
        flip_screen = bit_val;
        break;
      case 4: // 7D84: Interrupt (NMI) enable
        irq_enable[0] = bit_val;
        break;
      case 5: // 7D85: Trigger DMA per copiare gli sprite
        if (bit_val)
          memcpy(memory + 0x1000, memory + 0x0900, 1024);
        break;
      case 6: // 7D86: Palette bank bit 0
        if (bit_val)
          palette_bank |= 1; // Imposta bit 0 a 1
        else
          palette_bank &= ~1; // Azzera bit 0
        break;
      case 7: // 7D87: Palette bank bit 1
        if (bit_val)
          palette_bank |= 2; // Imposta bit 1 a 1 (il valore 2 corrisponde a 0...010 in binario)
        else
          palette_bank &= ~2; // Azzera bit 1
        break;
    }
    return;
  }
}

void dkongjr::prepare_frame(void) {
  active_sprites = 0;

  for (int idx = 0; idx < 96 && active_sprites < 92; idx++) {
    unsigned char *sprite_base_ptr = memory + 0x1000 + 4 * idx;
    if (sprite_base_ptr[0] == 0) continue;

    struct sprite_S spr;
    spr.x = 224 + 8 - sprite_base_ptr[0] - 1; //-1
    spr.y = 224 - 24 - sprite_base_ptr[3];
    spr.code = sprite_base_ptr[1] & 0x7f;
    spr.color = sprite_base_ptr[2] & 0x0f;

    // Leggi i flag di flip originali dall'hardware.
    int original_flip_x = (sprite_base_ptr[2] & 0x80) ? 1 : 0; // Bit 0 per FLIP_X
    int original_flip_y = (sprite_base_ptr[1] & 0x80) ? 2 : 0; // Bit 1 per FLIP_Y

    // Combina i flip originali
    int original_flags = original_flip_x | original_flip_y;

    // Per correggere la rotazione e lo specchiamento, invertiamo SOLO il flip Y.
    // L'operazione XOR con 2 (binario b10) inverte il bit 1 (Flip Y)
    // e lascia invariato il bit 0 (Flip X).
    spr.flags = original_flags ^ 1; // Inverti solo Flip Y

    // Gestione Flip Screen (modalità cocktail)
    if (flip_screen) {
        spr.x = 224 - 16 - spr.x;
        spr.y = 224 - 16 - spr.y;
        spr.flags ^= 3; // Per la modalità cocktail, invertiamo entrambi
    }

    // Aggiungi alla lista
    if ((spr.y > -16) && (spr.y < 288) && (spr.x > -16) && (spr.x < 224)) {
      sprite[active_sprites++] = spr;
    }
  }
}

// render one of 36 tile rows (8 x 224 pixel lines)
void dkongjr::render_row(short row) {
  const blit::Strip strip = {frame_buffer, DKONGJR_STRIP_W, (int16_t)(8 * row)};

  // 32 tile rows on the panel rows 2-33
  if (row >= 2 && row < 34) {
    // the gfx bank selects tiles 256-511
    const unsigned short (*tiles)[8] = dkongjr_tilemap.data() + 256 * gfx_bank;
    // MAME dkong_bg_tile_info: one color per native column and 4 native
    // rows, color code = addr % 32 + 32 * (addr / 32 / 4)
    const unsigned short (*colors)[4] = dkongjr_colormap.data()[palette_bank];

    for (int col = 0; col < 28; col++) {
      const unsigned short addr = tileaddr[row][col];
      const unsigned char code = memory[0x1400 + addr];
      // skip blank tiles (0x10)
      if (code == 0x10) continue;
      // tiles fill the strip's 8 lines: rows() without draw()'s clip
      const blit::Cells<uint16_t> tile = {tiles[code], 8, 8};
      const unsigned short group = (addr % 32) + 32 * (addr / 32 / 4);
      blit::rows(strip, tile, 8 * col, 0, 0, 8, FLIP_NONE, colors[group], blit::SKIP_PEN0);
    }
  }

  // sprites, pen 0 transparent
  for (unsigned char s = 0; s < active_sprites; s++) {
    if ((sprite[s].y < 8 * (row + 1)) && ((sprite[s].y + 16) > 8 * row)) {
      // uint32_t[16] rows of 16 pixels = the same bytes as 2bpp cells
      const blit::Cells<uint16_t> spr = {(const uint16_t *)dkongjr_sprites[sprite[s].code], 16, 16};
      blit::draw(strip, spr, sprite[s].x, sprite[s].y, sprite[s].flags & 3,
                 dkongjr_colormap_sprite[palette_bank][sprite[s].color], blit::SKIP_PEN0);
    }
  }
}

const Logo &dkongjr::logo(void) {
  return dkongjr_logo;
}

#endif // GAME_DKONGJR
