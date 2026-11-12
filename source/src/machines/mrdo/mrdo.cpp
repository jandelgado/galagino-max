#include "../../catalog.h"
#ifdef GAME_MRDO

#include "mrdo.h"
#include "mrdo_rom1.h"
#include "mrdo_bg_tiles.h"
#include "mrdo_fg_tiles.h"
#include "mrdo_sprites.h"
#include "mrdo_sprite_colormap.h"
#include "mrdo_palette.h"

// Z80 opcode cycle table (static in Tables.h). The host test includes
// Z80.c, and with it Tables.h, into the same translation unit.
#ifndef MRDO_Z80_TABLES_INCLUDED
#include "../../cpus/z80/Tables.h"
#endif

// Z80 at 8.2 MHz / 2, 59.94 Hz (MAME mrdo.cpp)
static const int32_t CYCLES_PER_FRAME = 68402;
static const int32_t IRQ_ACK_CYCLES = 13;  // IM1 acknowledge
static const uint8_t OP_EI = 0xfb;
// 0150: EI / CALL 5647 / 0154: JR $
static const uint16_t IDLE_PC = 0x0154;

mrdo::mrdo()
  : mrdo_bg_tiles(mrdo_bg_tiles_blob),
    mrdo_fg_tiles(mrdo_fg_tiles_blob),
    mrdo_rom1(mrdo_rom1_blob),
    mrdo_sprites(mrdo_sprites_blob) { }

void mrdo::reset() {
  machineBase::reset();
  cpu[0].ICount = 0;
  irqPending = eiShadow = false;
  ignoreFireButton = 1;
}

void mrdo::start(void) {
  rom_ptr = mrdo_rom1.data();
  bg_tiles = mrdo_bg_tiles.data();
  fg_tiles = mrdo_fg_tiles.data();

  // rule D7: no first unpack after the emulation task started
  mrdo_sprites.data();
}

unsigned char mrdo::opZ80(unsigned short Addr) {
  return rom_ptr[Addr];
}

unsigned char mrdo::rdZ80(unsigned short Addr) {
  if (Addr < 0x8000)
    return rom_ptr[Addr];

  if (Addr >= 0x8000 && Addr <= 0x87FF) {
    if (Addr < 0x8400)
      return memory[Addr - 0x8000];
    else
      return memory[Addr - 0x8400 + 0x400];
  }

  if (Addr >= 0x8800 && Addr <= 0x8FFF) {
    if (Addr < 0x8C00)
      return memory[Addr - 0x8800 + 0x800];
    else
      return memory[Addr - 0x8C00 + 0xc00];
  }

  if (Addr >= 0xE000 && Addr <= 0xEFFF)
    return memory[Addr - 0xE000 + 0x1100];

  // Logica di gestione delle porte di input/registri
  switch (Addr) {
    case 0x9803: // --- PROTEZIONE MR. DO! ---
    {
      return protection_r();
    }
    case 0xA000: // Player 1
    {
      // Il gioco si aspetta input IP_ACTIVE_LOW.
      // Iniziamo con tutti i bit a 1 (pulsanti non premuti).
      unsigned char retval = 0xFF;

      // Legge lo stato attuale dei pulsanti fisici.
      unsigned char keymask = input->buttons_get();

      // Se un pulsante è premuto (bit a 1 in keymask), imposta il bit corrispondente a 0.
      if (keymask & BUTTON_LEFT)
        retval &= ~0x01;
      if (keymask & BUTTON_DOWN)
        retval &= ~0x02;
      if (keymask & BUTTON_RIGHT)
        retval &= ~0x04;
      if (keymask & BUTTON_UP)
        retval &= ~0x08;
      // if game started with fire button, do not jump to service mode...
      if (ignoreFireButton && !(keymask & BUTTON_FIRE))
        ignoreFireButton = 0;

      if(!ignoreFireButton && (keymask & BUTTON_FIRE)) {
        retval &= ~0x10;
    }

    // Player 1 START è sulla porta A000, bit 5 (0x20)
    if (keymask & BUTTON_START)
      retval &= ~0x20;
    return retval;
  }
  case 0xA001: // Player 2 / Coin
  {
    // Anche questa porta è IP_ACTIVE_LOW.
    unsigned char retval = 0xFF;
    unsigned char keymask = input->buttons_get();

    if (keymask & BUTTON_COIN)
      retval &= ~0x40;
    return retval;
  }
  case 0xA002: // DSW1
    return MRDO_DIP1;

  case 0xA003: // DSW2
    return MRDO_DIP2;
  }
  // Se l'indirizzo non corrisponde a nessuna mappatura, restituisci 0xFF
  return 0xff;
}

void mrdo::wrZ80(unsigned short Addr, unsigned char Value) {
  if (Addr >= 0x8000 && Addr <= 0x87FF) {
    if (Addr < 0x8400) { // Indirizzi 0x8000-0x83FF -> bg_colorram
      memory[Addr - 0x8000] = Value;
    }
    else { // Indirizzi 0x8400-0x87FF -> bg_videoram
      memory[Addr - 0x8400 + 0x400] = Value;
    }
    return;
  }

  if (Addr >= 0x8800 && Addr <= 0x8FFF) {
    if (Addr < 0x8C00) { // Indirizzi 0x8800-0x8BFF -> fg_colorram
      memory[Addr - 0x8800 + 0x800] = Value;
    }
    else { // Indirizzi 0x8C00-0x8FFF -> fg_videoram
      memory[Addr - 0x8C00 + 0xc00] = Value;
    }
    return;
  }

  if (Addr >= 0x9000 && Addr <= 0x90FF) {
    memory[Addr - 0x9000 + 0x1000] = Value;
    return;
  }

  if (Addr >= 0xE000 && Addr <= 0xEFFF) {
    memory[Addr - 0xE000 + 0x1100] = Value;
    return;
  }

  // Scritture su registri hardware
  if (Addr == 0x9800) {
    flipscreen_w = Value & 0x01;
    return;
  }
  // ...
  if (Addr == 0x9801) {
    // audio_trigger_chip0 = Value; // Non più necessario
    sn[0].write(Value);
    return;
  }

  if (Addr == 0x9802) {
    // audio_trigger_chip1 = Value; // Non più necessario
    sn[1].write(Value);
    return;
  }
  // ...
  if (Addr >= 0xF000 && Addr <= 0xF7FF) {
    scrollx_w = Value;
    return;
  }

  if (Addr >= 0xF800 && Addr <= 0xFFFF) {
    scrolly_w = Value;
    return;
  }
}

// Questa funzione simula la lettura dalla PAL di protezione.
unsigned char mrdo::protection_r() {
  unsigned short hl = cpu[0].HL.W;
  return (hl < 0x8000) ? mrdo_rom1[hl] : 0xFF;
}

// One frame of CPU time. The game runs in the vblank handler (and in tasks
// it starts with interrupts enabled), then waits in JR $. A new screen is
// drawn by one handler of up to 39000 instructions: it spans several
// frames, as on the board, and the vblanks in between stay pending.
// StepZ80 only counts prefixed opcodes, so the main opcode's cycles are
// charged here (Tables.h Cycles[]).
void mrdo::run_frame(void) {
  Z80 &z = cpu[0];
  irqPending = true;  // HOLD_LINE
  z.ICount += CYCLES_PER_FRAME;

  while (z.ICount > 0) {
    const bool enabled = (z.IFF & IFF_1) && !eiShadow;
    if (irqPending && enabled) {
      irqPending = false;
      IntZ80(&z, INT_IRQ);
      z.ICount -= IRQ_ACK_CYCLES;
    }

    // nothing left to do until the next vblank
    if (z.PC.W == IDLE_PC && enabled) {
      z.ICount = 0;
      break;
    }

    const uint8_t op = rom_ptr[z.PC.W];
    const int32_t left = z.ICount - Cycles[op];
    z.ICount = left;
    StepZ80(&z);

    // EI parks ICount for RunZ80; IRQs wait one more instruction
    eiShadow = op == OP_EI;
    if (eiShadow) {
      z.ICount = left;
    }
  }

  if (!game_started)
    game_started = 1;
}

void mrdo::prepare_frame(void) {
  active_sprites = 0;

  for (int i = 63; i >= 0; i--) {
    if (active_sprites >= 64)
      break;

    const uint8_t *sprite_data = memory + 0x1000 + (i * 4);

    uint8_t y_raw = sprite_data[1];
    if (y_raw != 0) {
      struct sprite_S *s = &sprite[active_sprites];

      // Coordinate originali del gioco (verticale)
      short x_raw = sprite_data[3];
      short y_bottom = 256 - y_raw;

      // Calcolo di s->x (asse orizzontale dello schermo)
      s->x = 224 - 1 - y_bottom;

      // Calcolo di s->y (asse verticale dello schermo)
      s->y = x_raw;

      // Applica l'offset di -16 pixel sull'asse verticale
      s->y += 16;

      // Carica codice e colore. Solo 128 sprite in ROM: l'hardware ignora
      // il bit 7 (MAME wraps modulo 128)
      s->code = sprite_data[0] & 0x7f;
      uint8_t attributes = sprite_data[2];
      s->color = attributes & 0x0F;

      s->flags = 0;

      // Trasformazione dei flag (questa logica è corretta)
      if (attributes & 0x10)
        s->flags |= SPRITE_FLIP_Y; // diventa FLIP Y nostro
  
      if (attributes & 0x20)
        s->flags |= SPRITE_FLIP_X; // diventa FLIP X nostro
  
      active_sprites++;
    }
  }
}

// The background scrolls in both axes and is turned by 90 degrees: along a
// screen line the world x (tile column) stays fixed and the world y steps
// down by one per pixel, so tile, colour and the tile's pixel row change
// only every 8 pixels (at most 25 runs per line).
void mrdo::render_background_strip(short screen_strip_row) {
  const int screen_width = 224;
  const int game_width = 192;
  const int border_width = (screen_width - game_width) / 2;
  // the game draws from tile column 2: fixed 16 pixel hardware offset
  const int world_y_offset = 32;

  const short buffer_y_start = (screen_strip_row - 2) * 8;

  for (int y_in_strip = 0; y_in_strip < 8; y_in_strip++) {
    const int world_x = (buffer_y_start + y_in_strip + scrollx_w) & 0xff;
    const int tile_col_x = world_x / 8;
    const int tile_y = world_x % 8;

    uint16_t *out = frame_buffer + y_in_strip * screen_width + border_width;
    int world_y = (game_width - 1 + scrolly_w + world_y_offset) & 0xff;
    int left = game_width;
    while (left > 0) {
      // pixels left in this tile: world y counts down to its row 0
      const int pixel_row = world_y % 8;
      const int run = pixel_row + 1 < left ? pixel_row + 1 : left;

      const unsigned short addr = (world_y / 8) * 32 + tile_col_x;
      const uint8_t attr = memory[addr];
      const uint16_t tile_code = memory[addr + 0x400] + ((attr & 0x80) ? 256 : 0);
      const uint16_t *colors = &mrdo_master_palette[(attr & 0x3F) * 4];
      const uint16_t transparent = (attr & 0x40) ? colors[0] : mrdo_master_palette[0];
      const uint8_t *pixels = bg_tiles[tile_code][tile_y] + 7 - pixel_row;

      for (int i = 0; i < run; i++) {
        const uint8_t pixel_index = pixels[i];
        out[i] = pixel_index ? colors[pixel_index] : transparent;
      }

      out += run;
      left -= run;
      world_y = (world_y - run) & 0xff;
    }
  }
}

void mrdo::blit_tile_fg(short row, char col) {
  if ((row < 2) || (row >= 34))
    return;

  // --- Sezione 1: Lettura dei dati ---
  unsigned short addr = tileaddr[row][col];
  uint8_t attr = memory[addr + 0x800];
  uint16_t tile_code = memory[addr + 0xc00];

  if (attr & 0x80)
    tile_code += 256;

  bool is_opaque = (attr & 0x40);
  uint8_t color_group_index = attr & 0x3F;
  uint16_t palette_base_offset = (color_group_index * 4);

  const uint8_t(*tile_data)[8] = fg_tiles[tile_code];
  const uint16_t *colors = &mrdo_master_palette[palette_base_offset];

  // Calcola il puntatore all'inizio della prima riga del tile
  unsigned short *row_ptr = frame_buffer + 8 * col; // Assumendo che Y sia gestito dal loop chiamante

  // Itera sulle 8 righe del tile
  for (char r = 0; r < 8; r++) {
    // Itera sugli 8 pixel della riga
    for (char c = 0; c < 8; c++) {
      uint8_t pixel_index = tile_data[r][c];

      if (pixel_index || is_opaque)
        row_ptr[c] = colors[pixel_index];
    }
    // Passa alla riga successiva nel framebuffer
    row_ptr += 224;
  }
}

void mrdo::blit_sprite(short row, unsigned char s_idx) {
  const struct sprite_S *s = &sprite[s_idx];

  short strip_y_start = row * 8;
  short strip_y_end = strip_y_start + 7;

  if ((s->y + 15) < strip_y_start || s->y > strip_y_end)
    return;

  const uint16_t *colors = mrdo_sprite_colormap[s->color];

  for (int y_local = 0; y_local < 8; y_local++) {
    short current_screen_y = strip_y_start + y_local;

    if (current_screen_y >= s->y && current_screen_y < (s->y + 16)) {
      int sprite_y = current_screen_y - s->y;

      // Applica il FLIP_Y se richiesto dal gioco
      if (s->flags & SPRITE_FLIP_Y)
        sprite_y = 15 - sprite_y;

      sprite_y = 15 - sprite_y;

      uint16_t *ptr = frame_buffer + (y_local * 224) + s->x;

      for (int x = 0; x < 16; x++) {
        if ((s->x + x) >= 0 && (s->x + x) < 224) {
          int sprite_x = x;
          if (s->flags & SPRITE_FLIP_X)
            sprite_x = 15 - sprite_x;

          uint8_t pixel_index = mrdo_sprites[s->code][sprite_y][sprite_x];

          if (pixel_index != 0)
            *ptr = colors[pixel_index];
        }
        ptr++;
      }
    }
  }
}

void mrdo::render_row(short row) {
  // 1. CONTROLLO DI SICUREZZA: Esegui il rendering solo per le righe visibili.
  //    Le righe di tile visibili vanno dalla 2 alla 33 (incluse).
  //    Questo previene qualsiasi accesso fuori dai limiti della memoria.
  if (row < 2 || row >= 34)
    return; // Non fare nulla per le righe non visibili.

  // Ipotizziamo che il bit 1 (0x02) del registro 0x9800 abiliti il background.
  // Prova con 0x02, se non funziona prova con 0x04.
  bool background_enabled = ((flipscreen_w & 0x02) == 0);

  // Disegna il background SCROLLATO solo se è abilitato e se la riga è visibile.
  if (background_enabled && (row >= 2 && row < 34))
    render_background_strip(row);

  for (char col = 2; col < 26; col++) {
    blit_tile_fg(row, col);
  }

  // render sprites
  for (unsigned char s = 0; s < active_sprites; s++) {
    blit_sprite(row, s);
  }
}

const Logo &mrdo::logo(void) {
  return mrdo_logo;
}

#ifdef LED_PIN
void mrdo::gameLeds(CRGB *leds) {
  // mrdo: slow yellow on green "knight rider" ...
  static char sub_cnt = 0;
  if (sub_cnt++ == 32) {
    sub_cnt = 0;

    // and also do the marquee LEDs
    static char led = 0;

    char il = (led < NUM_LEDS) ? led : ((2 * NUM_LEDS - 2) - led);
    for (char c = 0; c < NUM_LEDS; c++) {
      if (c == il)
        leds[c] = LED_YELLOW;
      else
        leds[c] = LED_GREEN;
    }
    led = (led + 1) % (2 * NUM_LEDS - 2);
  }
}

void mrdo::menuLeds(CRGB *leds) {
  static const CRGB menu_leds[7] = {LED_RED, LED_GREEN, LED_YELLOW, LED_YELLOW, LED_YELLOW, LED_GREEN, LED_RED};
  memcpy(leds, menu_leds, NUM_LEDS * sizeof(CRGB));
}
#endif

#endif // GAME_MRDO
