#include "../../catalog.h"
#ifdef GAME_BOMBJACK

#include "bombjack.h"
#include "bombjack_rom1.h"
#include "bombjack_rom2.h"
#include "bombjack_bg_maps.h"
#include "bombjack_bg_tiles.h"
#include "bombjack_fg_tiles.h"
#include "bombjack_sprites.h"
#include "../../emulation/blit.h"

// frame_buffer width: the ROT90 panel width
static const int16_t BOMBJACK_STRIP_W = 224;

// Unpack eagerly. Blocks come from romconv (<game>_arena_plan.h): any order fits.
// Also caches the pointers the hot paths read (see bombjack.h).
bombjack::bombjack()
  : bombjack_bg_maps(bombjack_bg_maps_blob),
    bombjack_bg_tiles(bombjack_bg_tiles_blob),
    bombjack_fg_tiles(bombjack_fg_tiles_blob),
    bombjack_rom_cpu1(bombjack_rom_cpu1_blob),
    bombjack_rom_cpu2(bombjack_rom_cpu2_blob),
    bombjack_sprites_16x16(bombjack_sprites_16x16_blob),
    bombjack_sprites_32x32(bombjack_sprites_32x32_blob) {
	rom_cpu1_ptr = bombjack_rom_cpu1.data();
	sprites_32x32_ptr = bombjack_sprites_32x32.data();
	sprites_16x16_ptr = bombjack_sprites_16x16.data();
	bg_tiles_ptr = bombjack_bg_tiles.data();
	fg_tiles_ptr = bombjack_fg_tiles.data();
	rom_cpu2_ptr = bombjack_rom_cpu2.data();
	bg_maps_ptr = bombjack_bg_maps.data();
}

void bombjack::reset() {
  machineBase::reset();
}

// Main CPU: ROM (two ranges of one image), RAM, video and color RAM. Video
// RAM writes stay with ioWrite (one is the boot marker), as do sprite RAM
// (128 bytes), palette and I/O. Audio CPU: ROM and RAM; their A15 mirrors
// are not used by the program and stay with ioRead / ioWrite.
void bombjack::start() {
  static const uint16_t VIDEO_RAM = 0x1000, COLOR_RAM = 0x1400, AUDIO_RAM = 0x1882;  // in `memory`

  maps[0].mapRead(0x0000, 0x7fff, rom_cpu1_ptr);
  maps[0].mapRead(0xc000, 0xdfff, rom_cpu1_ptr + 0xc000);
  maps[0].mapRead(0x8000, 0x8fff, memory);
  maps[0].mapWrite(0x8000, 0x8fff, memory);
  maps[0].mapRead(0x9000, 0x93ff, memory + VIDEO_RAM);
  maps[0].mapRead(0x9400, 0x97ff, memory + COLOR_RAM);
  maps[0].mapWrite(0x9400, 0x97ff, memory + COLOR_RAM);

  maps[1].mapRead(0x0000, AUDIO_ROM_SIZE - 1, rom_cpu2_ptr);
  maps[1].mapRead(0x4000, 0x47ff, memory + AUDIO_RAM);
  maps[1].mapWrite(0x4000, 0x47ff, memory + AUDIO_RAM);
  selectCpu(0, maps[0]);
}

unsigned char bombjack::ioFetch(unsigned short Addr) {
  if (current_cpu == 0)
    return rom_cpu1_ptr[Addr];
  else
    return Addr < AUDIO_ROM_SIZE ? rom_cpu2_ptr[Addr] : 0xFF;
}

unsigned char bombjack::ioRead(unsigned short Addr) {
  if (current_cpu == 0) {
    if (Addr >= 0x9800 && Addr <= 0x987F) { return memory[Addr - 0x9800 + 0x1000 + 0x400 + 0x400]; } // 128 bytes
    if (Addr >= 0x9A00 && Addr <= 0x9A01) { return memory[Addr - 0x9A00 + 0x1000 + 0x400 + 0x400 + 0x80]; } // 2 bytes

    // --- Gestione delle porte di I/O (Input e DIP Switches) ---
    if ((Addr & 0xFFF8) == 0xB000) { // Controlla l'indirizzo base 0xB000 con mirror
      switch (Addr & 0xB007) { // Maschera per i mirror
      case PORT_P1_IN: {
        unsigned char keymask = input->buttons_get();
        unsigned char retval = 0x00; // Inizia con tutti i bit a 0 (rilasciato)

        // Il gioco si aspetta IP_ACTIVE_HIGH, quindi mettiamo il bit a 1 se il pulsante è premuto
        if (keymask & BUTTON_RIGHT)
          retval |= 0x01;
        if (keymask & BUTTON_LEFT)
          retval |= 0x02;
        if (keymask & BUTTON_UP)
          retval |= 0x04; // NOTA: Joystick UP e DOWN sono scambiati nel tuo codice originale
        if (keymask & BUTTON_DOWN)
          retval |= 0x08;
        if (keymask & BUTTON_FIRE && game_started) //skip service when fire is pressed
          retval |= 0x10;

        // Gli input di servizio (START/COIN) sono su un'altra porta, quindi qui non servono.
        return retval;
      }
      case PORT_P2_IN:
        return 0x00;
      case PORT_SYSTEM_IN: {
        unsigned char keymask1 = input->buttons_get();
        unsigned char retval1 = 0x00; // Inizia con tutti i bit a 0

        if (keymask1 & BUTTON_COIN)
          retval1 |= 0x01;
        if (keymask1 & BUTTON_START)
          retval1 |= 0x04;
        return retval1;
      }
      case PORT_WATCHDOG:
        return 0xFF; // Valore non importante
      case PORT_DSW1_IN:
        return BOMBJACK_DIP1 | (input->demoSoundsOff() ? BOMBJACK_DIP_DEMOSOUNDS_OFF : BOMBJACK_DIP_DEMOSOUNDS_ON);
      case PORT_DSW2_IN:
        return BOMBJACK_DIP2;
      }
    }
  }
  else if (current_cpu == 1) {
    Addr &= 0x7fff;   // a15 is unused

    // --- Audio CPU Read Logic ---
    // Handle ROM reads
    if (Addr < AUDIO_ROM_SIZE) { return rom_cpu2_ptr[Addr]; }

    // Handle RAM reads
    if (Addr >= 0x4000 && Addr <= 0x47FF) { return memory[(Addr - 0x4000 + 0x1000 + 0x400 + 0x400 + 0x80 + 2)]; }

    // Handle Sound Latch read
    if (Addr == 0x6000) {
      unsigned char value = sound_latch;
      if (sound_latch_backup != sound_latch)
        m_mmi_skip_audio_cpu = true;

      sound_latch_backup = sound_latch;
      sound_latch = 0;
      return value;
    }
  }

  // If no case matches, return a default value for an open bus
  return 0xFF;
}

void bombjack::ioWrite(unsigned short Addr, unsigned char Value) {
  if (current_cpu == 0) {
    // --- DEBUG MIRATO ---
    // Monitoriamo l'area di memoria dove dovrebbe apparire la scritta "SIDE-ONE".
    // L'hexdump mostra che è intorno all'offset 0x140.
    if (Addr == 0x9144 && Value == 83) {
      if (game_started == 0) {
        // Trovato il trigger! Imposta game_started a 1.
        // Questo sbloccherà la sincronizzazione in emulate_frame.
        game_started = 1;
        printf("game_started\n");
      }
    }
    if (Addr >= 0x9000 && Addr <= 0x93FF) {
      memory[Addr - 0x9000 + 0x1000] = Value;
      return;
    }

    if (Addr >= 0x9800 && Addr <= 0x987F) {
      memory[Addr - 0x9800 + 0x1000 + 0x400 + 0x400] = Value;
      return;
    }

    if (Addr >= 0x9A00 && Addr <= 0x9A01) {
      memory[Addr - 0x9A00 + 0x1000 + 0x400 + 0x400 + 0x80] = Value;
      return;
    }

    if (Addr >= 0x9C00 && Addr <= 0x9CFF) {
      palette[Addr - 0x9C00] = Value;
      uint8_t b_p, b_d;
      if (Addr & 1) {
        b_p = palette[Addr - 0x9C01];
        b_d = Value;
      }
      else {
        b_p = Value;
        b_d = palette[Addr - 0x9C00 + 1];
      }

      int r = (b_p & 15) | (b_p << 4), g = (b_p & 240) | (b_p >> 4), b = (b_d & 15) | (b_d << 4);
      uint16_t c = ((r & 248) << 8) | ((g & 252) << 3) | (b >> 3);

      int i = (Addr - 0x9C00) / 2;
      bombjack_palette[i] = (c >> 8) | (c << 8);
      return;
    }

    if (Addr == 0x9E00) {
      m_bg_image = Value;
      return;
    }

    if (Addr == 0xB000) {
      m_nmi_on = (Value & 0x01);
      return;
    }

    if (Addr == 0xB003) {
      return;
    }

    // flip screen: not drawn. Set only in cocktail mode (player 2); upright,
    // single player it stays 0 (host run, 30000 frames, default DIPs)
    if (Addr == 0xB004) {
      m_flip = (Value & 0x01);
      return;
    }

    if (Addr == 0xB800) {
      sound_latch = Value;
      return;
    }

    return; // Se l'indirizzo non corrisponde a nulla, non facciamo niente.
  }
  else if (current_cpu == 1) {
    Addr &= 0x7fff;   // a15 is unused

    // Scrittura nella RAM audio
    if (Addr >= 0x4000 && Addr <= 0x47ff) {
      memory[(Addr - 0x4000 + 0x1000 + 0x400 + 0x400 + 0x80 + 2)] = Value; //& 0x07FF
      return;
    }
  }
}

void bombjack::outZ80(unsigned short Port, unsigned char Value) {
  int chip_id = -1;
  if ((Port & 0xFF) <= 0x01)
    chip_id = 0;
  else if ((Port & 0xFF) >= 0x10 && (Port & 0xFF) <= 0x11)
    chip_id = 1;
  else if ((Port & 0xFF) >= 0x80 && (Port & 0xFF) <= 0x81)
    chip_id = 2;
  else
    return;

  if ((Port & 1) == 0) { // Scrittura all'indirizzo del registro
    ay_address[chip_id] = Value & 0x0F;
  }
  else { // Scrittura ai dati del registro
    soundregs[(chip_id * 16) + ay_address[chip_id]] = Value;
  }
}

unsigned char bombjack::inZ80(unsigned short Port) {
  if ((Port & 0xFF) == 0x01)
    return soundregs[ay_address[0]];
  else if ((Port & 0xFF) == 0x11)
    return soundregs[(1 * 16) + ay_address[1]];
  else if ((Port & 0xFF) == 0x81)
    return soundregs[(2 * 16) + ay_address[2]];
  else
    return 0xff;
}

void bombjack::run_frame(void) {
  for (int i = 0; i < INST_PER_FRAME; i++) {
    selectCpu(0, maps[0]); StepZ80(&cpu[0]); StepZ80(&cpu[0]); StepZ80(&cpu[0]); StepZ80(&cpu[0]);
    selectCpu(1, maps[1]); StepZ80(&cpu[1]); StepZ80(&cpu[1]); StepZ80(&cpu[1]);
  }

  // NMI per la CPU Principale (già corretto, è GATED)
  if (m_nmi_on) {
    selectCpu(0, maps[0]);
    IntZ80(&cpu[0], INT_NMI);
  }

  if (m_mmi_skip_audio_cpu) {
    m_mmi_skip_audio_cpu = false;
    return;
  }

  // NMI per la CPU Audio (DEVE ESSERE INCONDIZIONATO)
  selectCpu(1, maps[1]);
  IntZ80(&cpu[1], INT_NMI);
}

void bombjack::prepare_frame(void) {
  uint8_t large_sprite_rev = (memory[0 + 0x1000 + 0x400 + 0x400 + 0x80] > memory[1 + 0x1000 + 0x400 + 0x400 + 0x80]) ? 1 : 0;
  uint8_t large_sprite_start_idx = memory[large_sprite_rev + 0x1000 + 0x400 + 0x400 + 0x80];
  uint8_t large_sprite_end_idx = memory[(large_sprite_rev + 0x1000 + 0x400 + 0x400 + 0x80) ^ 1];
  active_sprites = 0;

  // MAME's order: slot 31 first, the lowest slot on top. Only 24 slots
  // (HTOTAL / 16): MAME never draws slots 0-7.
  for (int slot = 31; slot >= 8; slot--) {
    unsigned char *sprite_base_ptr = (memory + 0x1000 + 0x400 + 0x400) + 4 * slot;
    uint8_t code_low = sprite_base_ptr[0];

    struct sprite_S spr;

    spr.is_32x32 = ((slot / 2) > large_sprite_start_idx) && ((slot / 2) <= large_sprite_end_idx);

    if (spr.is_32x32) {
      if (slot & 1)
        continue;
      spr.code = code_low & 0x3F;
    }
    else {
      spr.code = code_low;
    }

    spr.color_block = (sprite_base_ptr[1] & 0x0F) << 3;
    // ROT90 cells: flip x mirrors the rows, flip y the pixels
    spr.flags = ((sprite_base_ptr[1] & 0x40) ? FLIP_ROWS : 0) |
                ((sprite_base_ptr[1] & 0x80) ? FLIP_PIXELS : 0);

    // MAME: screen y = 241 - b2 (32x32: 225 - b2), panel x = 239 - y - (size - 1)
    spr.x = sprite_base_ptr[2] - 17;
    spr.y = sprite_base_ptr[3];

    // x >= -17, y 0..255: only a 16x16 sprite at x -17 / -16 stays off
    // screen (MAME draws empty slots too)
    if (spr.x > (spr.is_32x32 ? -32 : -16))
      sprite[active_sprites++] = spr;
  }
}

// frame_buffer arrives cleared (renderRow()), so pen 0 and an invisible
// background need no writes. MAME draws the background opaque (pen 0, tile
// 0 when off), but pen 0 of every background color stays black and tile 0
// is empty (host run, 20000 frames): skipping it looks the same and is
// cheaper. Cells in panel orientation (romconv, ROT90):
// a source row is a panel column, so source flip y mirrors the pixels and
// sprite flip x the rows (prepare_frame).
void bombjack::render_row(short row) {
  const blit::Strip strip(frame_buffer, BOMBJACK_STRIP_W, 8 * row);

  // Background, ROT90 as the fg: panel (x, y) shows source pixel
  // (y - 16, 239 - x). Tile map column c is panel lines 16 + 16c.. (c
  // 0..15), map row r panel x 16 * (14 - r) (r 14..1); the strip shows one
  // half of that tile column.
  if ((m_bg_image & 0x10) && row >= 2 && row < 34) {
    const uint32_t (*tiles)[32] = bg_tiles_ptr;
    const int col = (row - 2) >> 1;
    const uint8_t first = ((row - 2) & 1) * 8;
    const uint8_t *map = bg_maps_ptr + (m_bg_image & 7) * 0x0200 + col;
    for (int map_row = 14; map_row >= 1; map_row--) {
      const uint8_t attr = map[map_row * 16 + 0x100];
      const blit::Cells<uint32_t> tile = {tiles[map[map_row * 16]], 16, 16};
      blit::rows(strip, tile, (14 - map_row) * 16, 0, first, blit::LINES,
                 (attr & 0x80) ? FLIP_PIXELS : FLIP_NONE, &bombjack_palette[(attr & 0x0F) << 3],
                 blit::SKIP_PEN0);
    }
  }

  // Foreground and sprites only on panel lines 16-271
  if (row < 2 || row >= 34) {
    return;
  }

  const uint32_t (*chars)[8] = fg_tiles_ptr;
  for (int col = 0; col < 28; col++) {
    const unsigned short tilemap_index = tileaddr[row][col];
    const uint8_t clr = memory[tilemap_index + 0x1400];
    const blit::Cells<uint32_t> tile = {chars[memory[tilemap_index + 0x1000] | ((clr & 0x10) << 4)], 8, 8};
    blit::rows(strip, tile, col * 8, 0, 0, blit::LINES, FLIP_NONE,
               &bombjack_palette[(clr & 0x0F) << 3], blit::SKIP_PEN0);
  }

  // Sprites: panel x = x, panel line = y + 16
  const uint32_t (*small)[32] = sprites_16x16_ptr;
  const uint32_t (*large)[128] = sprites_32x32_ptr;
  for (unsigned char s = 0; s < active_sprites; s++) {
    const sprite_S &spr = sprite[s];
    const blit::Cells<uint32_t> e = spr.is_32x32 ? blit::Cells<uint32_t>{large[spr.code], 32, 32}
                                                 : blit::Cells<uint32_t>{small[spr.code], 16, 16};
    blit::draw(strip, e, spr.x, spr.y + 16, spr.flags, &bombjack_palette[spr.color_block],
               blit::SKIP_PEN0);
  }
}

const Logo &bombjack::logo(void) {
  return bombjack_logo;
}

#ifdef LED_PIN
void bombjack::gameLeds(CRGB *leds) {
  static char sub_cnt = 0;
  if(sub_cnt++ == 16) {
    sub_cnt = 0;
    static char step = 0;
    for(char c = 0; c < NUM_LEDS; c++) {
      leds[c] = LED_BLACK;
    }
    if(step < NUM_LEDS - 1) {
      leds[step] = LED_YELLOW;
      leds[NUM_LEDS - 1] = LED_RED;
    } else {
      for(char c = 0; c < NUM_LEDS; c++) {
        leds[c] = (step % 2 == 0) ? LED_RED : LED_MAGENTA;
      }
    }
    step = (step + 1) % (NUM_LEDS + 4);
  }
}

const CRGB bombjack::MENU_LEDS[NUM_LEDS] = {LED_BLUE, LED_RED, LED_YELLOW, LED_WHITE, LED_YELLOW, LED_RED, LED_BLUE};
#endif

#endif // GAME_BOMBJACK
