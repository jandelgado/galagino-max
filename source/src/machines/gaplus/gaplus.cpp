#include "../../catalog.h"
#ifdef GAME_GAPLUS

#include "gaplus.h"
#include "../../emulation/spriteflip.h"

static const uint16_t VRAM_WATCH_END = 0x07ff;  // main writes here start the game
static const int16_t GAPLUS_WIDTH = 224;        // frame_buffer row
static const uint8_t TILE_PENS = 4, SPRITE_PENS = 8;  // sprites 3bpp

gaplus::gaplus()
  : gaplus_colormap_sprites(gaplus_colormap_sprites_blob),
    gaplus_rom_main(gaplus_rom_main_blob),
    gaplus_rom_sub(gaplus_rom_sub_blob),
    gaplus_rom_sub2(gaplus_rom_sub2_blob),
    gaplus_sample_bang(gaplus_sample_bang_blob),
    gaplus_sprites(gaplus_sprites_blob),
    gaplus_tilemap(gaplus_tilemap_blob),
    rom_main(gaplus_rom_main.data()),
  rom_sub(gaplus_rom_sub.data()),
  rom_sub2(gaplus_rom_sub2.data()),
  tiles(gaplus_tilemap.data()),
  cmap_tiles(gaplus_colormap_tiles),
  cmap_prio(gaplus_colormap_tiles_prio),
  cmap_sprites(gaplus_colormap_sprites.data()),
  sprites(gaplus_sprites.data()) {
  // triggered by the emulated CPU: unpack now, not mid-frame
  gaplus_sample_bang.data();
  maps = Arena::create<CpuMaps>();
}

void gaplus::reset() {
  machineBase::reset();

  main_irq_mask = sub_irq_mask = sub2_irq_mask = 0;
  subs_reset = 1;     // sreset_w: al power-on sub+sub2 in reset, suono muto
  wsg_enable = 0;
  io_reset = 1;       // freset_w: namcoio in reset al power-on

  snd_bang.stop();

  memset(starfield_control, 0, sizeof(starfield_control));
  starfield_framecount = 0;
  for (int i = 0; i < GAPLUS_NUM_STARS; i++) {
    star_x[i] = gaplus_starseed[i].x;
    star_y[i] = gaplus_starseed[i].y;
    star_col[i] = gaplus_starseed[i].col;
    star_set[i] = gaplus_starseed[i].set;
  }

  io_chips_reset();

  map_cpus();
  m6809_reset_map(&main_cpu, maps->main.pages());
  m6809_reset_map(&sub_cpu, maps->sub.pages());
  m6809_reset_map(&sub2_cpu, maps->sub2.pages());
}

// Plain RAM and ROM of the three CPUs; the handlers keep I/O, the IRQ and
// reset controls and the main CPU's VRAM writes until the game started.
void gaplus::map_cpus(void) {
  MemMap &m = maps->main;
  m.mapRead(0x0000, 0x1fff, memory);
  m.mapWrite(VRAM_WATCH_END + 1, 0x1fff, memory + VRAM_WATCH_END + 1);
  m.mapRead(0x6000, 0x63ff, memory + GAPLUS_15XX_OFF);
  m.mapWrite(0x6000, 0x63ff, memory + GAPLUS_15XX_OFF);
  m.mapRead(0xa000, 0xffff, rom_main);

  MemMap &s = maps->sub;
  s.mapRead(0x0000, 0x1fff, memory);
  s.mapWrite(0x0000, 0x1fff, memory);
  s.mapRead(0xa000, 0xffff, rom_sub);

  MemMap &s2 = maps->sub2;
  s2.mapRead(0x0000, 0x03ff, memory + GAPLUS_15XX_OFF);
  s2.mapWrite(0x0000, 0x03ff, memory + GAPLUS_15XX_OFF);
  s2.mapRead(0xe000, 0xffff, rom_sub2);
}

void gaplus::io_chips_reset(void) {
  io[0].reset();
  io[1].reset();
  memset(customio3_ram, 0, sizeof(customio3_ram));
}

// ============================================================================
// Chip semplice @0x6820-0x682F (customio_3): cabinet/service + trigger
// sample esplosione (IGNORATO, nessun .wav nel romset: vedi project_gaplus.md)
// ============================================================================

unsigned char gaplus::customio3_r(unsigned char offset) {
  unsigned char mode = customio3_ram[8];
  switch (offset) {
    case 0: return 0x0F;   // IN2: cabinet upright (bit2=1) + service rilasciato (bit3=1)
    case 1: return (mode == 2) ? customio3_ram[1] : 0x0F;
    case 2: return (mode == 2) ? 0x0F : 0x0E;
    case 3: return (mode == 2) ? customio3_ram[3] : 0x01;
    default: return customio3_ram[offset];
  }
}

// ============================================================================
// Bus M6809 — dispatch per puntatore di stato (main/sub/sub2)
// Indirizzamento a BIT DI INDIRIZZO per gli enable IRQ e i reset (NON un
// LS259 dati come mappy/circusc): vedi project_gaplus.md per i range esatti.
// ============================================================================

// I/O only: RAM and ROM are in the maps
unsigned char gaplus::m6809_read(m6809_state *s, uint16_t addr) {
  if (s != &main_cpu) {
    return 0xFF;
  }
  if ((addr & 0xFFF0) == 0x6800) return io[0].read(addr);   // 56XX input
  if ((addr & 0xFFF0) == 0x6810) return io[1].read(addr);   // 58XX dip
  if ((addr & 0xFFF0) == 0x6820) return customio3_r(addr & 0x0F);
  return 0xFF;
}

void gaplus::m6809_write(m6809_state *s, uint16_t addr, uint8_t val) {
  if (s == &sub_cpu) {
    if ((addr & 0xF000) == 0x6000) {                // irq_2_ctrl_w: bit0 indirizzo
      sub_irq_mask = addr & 1;
      if (!sub_irq_mask) sub_cpu.irq_pending = 0;
    }
    return;   // ROM, ignorato
  }

  if (s == &sub2_cpu) {
    if (addr >= 0x4000 && addr < 0x8000) {          // irq_3_ctrl_w: bit13 offset
      sub2_irq_mask = (addr < 0x6000) ? 1 : 0;
      if (!sub2_irq_mask) sub2_cpu.irq_pending = 0;
    }
    return;   // watchdog (0x2000-0x3FFF) / ROM, ignorati
  }

  // main
  if (addr <= VRAM_WATCH_END) {
    memory[addr] = val;
    // first character in VRAM: boot done, VRAM writes go to the map
    if (val != 0) {
      game_started = 1;
      maps->main.mapWrite(0x0000, VRAM_WATCH_END, memory);
    }
    return;
  }

  if ((addr & 0xFFF0) == 0x6800) { io[0].write(addr, val); return; }
  if ((addr & 0xFFF0) == 0x6810) { io[1].write(addr, val); return; }
  if ((addr & 0xFFF0) == 0x6820) {
    unsigned char off = addr & 0x0F;
    if (off == 9 && val >= 0x0F) {
      snd_bang.start(gaplus_sample_bang.data(), gaplus_sample_bang_samples);
    }
    customio3_ram[off] = val;
    return;
  }

  if ((addr & 0xF000) == 0x7000) {                  // irq_1_ctrl_w: bit11 offset
    main_irq_mask = ((addr - 0x7000) & 0x800) ? 0 : 1;
    if (!main_irq_mask) main_cpu.irq_pending = 0;
    return;
  }
  if ((addr & 0xF000) == 0x8000) {                  // sreset_w: bit11 offset
    unsigned char running = ((addr - 0x8000) & 0x800) ? 0 : 1;
    if (running && subs_reset) {
      m6809_reset_map(&sub_cpu, maps->sub.pages());
      m6809_reset_map(&sub2_cpu, maps->sub2.pages());
    }
    subs_reset = !running;
    wsg_enable = running;
    return;
  }
  if ((addr & 0xF000) == 0x9000) {                  // freset_w: bit11 offset
    unsigned char new_io_reset = ((addr - 0x9000) & 0x800) ? 1 : 0;
    if (new_io_reset && !io_reset) io_chips_reset();
    io_reset = new_io_reset;
    return;
  }
  if ((addr & 0xF800) == 0xA000) {                  // starfield_control_w
    starfield_control[addr & 3] = val;
    return;
  }

  // addr >= 0xA000 (fuori dai range sopra): ROM, ignorato
}

unsigned char gaplus::m6809_read_opcode(m6809_state *s, uint16_t addr) {
  return m6809_read(s, addr);
}

// ============================================================================
// Frame loop: interleave fine 3 CPU + vblank (stesso schema di mappy/todruaga)
// ============================================================================

void gaplus::run_frame(void) {
  for (int i = 0; i < GAPLUS_SLICES; i++) {
    m6809_step(&main_cpu, 4);
    if (!subs_reset) {
      m6809_step(&sub_cpu, 4);
      m6809_step(&sub2_cpu, 4);
    }
  }

  if (main_irq_mask)
    m6809_irq(&main_cpu);

  if (!subs_reset) {
    if (sub_irq_mask)  m6809_irq(&sub_cpu);
    if (sub2_irq_mask) m6809_irq(&sub2_cpu);
  }

  if (!io_reset) {
    // namcoio_1 = 56XX (input), namcoio_2 = 58XX (dip); no DIP multiplexer
    io[0].run56([this](uint8_t p) { return io_in(0, p); }, [](uint8_t) {});
    io[1].run58([this](uint8_t p) { return io_in(1, p); }, [](uint8_t) {});
  }

  starfield_advance();
}

// ============================================================================
// Namco 56XX (chip0, input)
// Namco 58XX (chip1, dip)
// ============================================================================

// port with 4 bits, ACTIVE LOW (1 = not pressed).
// chip 0 (56XX): 0=COINS 1=P1 2=P2 3=BUTTONS
// chip 1 (58XX): 0=DSWA_HIGH 1=DSWB_LOW 2=DSWB_HIGH 3=DSWA_LOW
unsigned char gaplus::io_in(unsigned char chip, unsigned char port) {
  unsigned char keymask = input->buttons_get();
  unsigned char v = 0x0F;

  if (chip == 0) {
    switch (port) {
      case 0:   // COINS: bit0 coin1, bit1 coin2, bit3 service
        if (keymask & BUTTON_COIN)  v &= ~0x01;
        break;
      case 1:   // P1 joystick: bit0 UP, bit1 RIGHT, bit2 DOWN, bit3 LEFT
        if (keymask & BUTTON_UP)    v &= ~0x01;
        if (keymask & BUTTON_RIGHT) v &= ~0x02;
        if (keymask & BUTTON_DOWN)  v &= ~0x04;
        if (keymask & BUTTON_LEFT)  v &= ~0x08;
        break;
      case 2:   // P2 (cocktail)
        break;
      case 3:   // BUTTONS: bit0 btn1 (fire), bit2 start1, bit3 start2
        if (keymask & BUTTON_FIRE)  v &= ~0x01;
        if (keymask & BUTTON_START) v &= ~0x04;
        break;
    }
    return v;
  }

  // chip 1: DIP switch (58XX, 4 porte indipendenti, nessun multiplex)
  unsigned char dswa_low = GAPLUS_DSWA_LOW & ~(input->demoSoundsOff() ? 0x00 : 0x08);
  switch (port) {
    case 0: return GAPLUS_DSWA_HIGH & 0x0F;
    case 1: return GAPLUS_DSWB_LOW  & 0x0F;
    case 2: return GAPLUS_DSWB_HIGH & 0x0F;
    case 3: return dswa_low & 0x0F;
  }
  return 0x0F;
}

// ============================================================================
// Starfield (CUS26): 3 set indipendenti, velocita' da starfield_control[1..3]
// (registro RAW MAME, il VALORE conta: 0x87 ferma, 0x85/0x86/0x06 giu',
// 0x80/0x82/0x81 su', 0x9f sinistra, 0xaf destra). Coordinate MAME: campo
// "x" (asse 288, largo) -> galagino y DIRETTO; campo "y" (asse 224, alto)
// -> galagino x INVERTITO (223-y), stesso schema sprite gia' validato per
// mappy/todruaga/galaga su questa famiglia hw. Vedi project_gaplus.md.
// ============================================================================

void gaplus::starfield_advance(void) {
  starfield_framecount++;
  if (!(starfield_control[0] & 1))
    return;

  for (int i = 0; i < GAPLUS_NUM_STARS; i++) {
    switch (starfield_control[star_set[i] + 1]) {
      case 0x87: break;                          // ferma
      case 0x85: case 0x86: star_x[i] += 1.0f; break;
      case 0x06: star_x[i] += 2.0f; break;
      case 0x80: star_x[i] -= 1.0f; break;
      case 0x82: star_x[i] -= 2.0f; break;
      case 0x81: star_x[i] -= 3.0f; break;
      case 0x9f: star_y[i] += 3.0f; break;
      case 0xaf: star_y[i] -= 3.0f; break;
    }

    if (star_x[i] < 16.0f)          star_x[i] += (288.0f - 32.0f);
    if (star_x[i] >= 288.0f - 16.0f) star_x[i] -= (288.0f - 32.0f);
    if (star_y[i] < 0.0f)            star_y[i] += 224.0f;
    if (star_y[i] >= 224.0f)         star_y[i] -= 224.0f;
  }
}

// ============================================================================
// Video — sprite (16x16 3bpp, raddoppio INDIPENDENTE X/Y + flag "duplicate")
// Coordinate MAME (X orizzontale 0..287, Y verticale 0..223) -> galagino:
//   gal_x = 208 - (sy + 16*y), gal_y = sx + 16*x (stesso schema mappy/
//   todruaga: sy/sx qui hanno costanti diverse, -8/-71 invece di +1/-40)
// ============================================================================

void gaplus::prepare_frame(void) {
  static const unsigned char gfx_offs[2][2] = { { 0, 1 }, { 2, 3 } };

  const unsigned char *tab1 = memory + 0x0F80;   // codice, colore
  const unsigned char *tab2 = memory + 0x1780;   // Y, X
  const unsigned char *tab3 = memory + 0x1F80;   // flag, enable/Xmsb

  active_sprites = 0;
  for (int offs = 0; offs < 0x80 && active_sprites < 124; offs += 2) {
    if (tab3[offs + 1] & 2)   // bit1 = disable
      continue;

    unsigned short code  = tab1[offs] | ((tab3[offs] & 0x40) << 2);
    unsigned char  color = tab1[offs + 1] & 0x3F;
    unsigned char  flagsb = tab3[offs];
    unsigned char  flipx = flagsb & 1;
    unsigned char  flipy = (flagsb >> 1) & 1;
    unsigned char  sizex = (flagsb >> 3) & 1;
    unsigned char  sizey = (flagsb >> 5) & 1;
    unsigned char  duplicate = flagsb & 0x80;

    int sx = tab2[offs + 1] + 0x100 * (tab3[offs + 1] & 1) - 71;
    int sy = 256 - tab2[offs] - 8;
    sy -= 16 * sizey;
    sy = (sy & 0xFF) - 32;

    for (unsigned char y = 0; y <= sizey; y++) {
      for (unsigned char x = 0; x <= sizex; x++) {
        short gal_x = 208 - (sy + 16 * y);
        short gal_y = sx + 16 * x;
        if (gal_x <= -16 || gal_x >= 224 || gal_y <= -16 || gal_y >= 288)
          continue;

        unsigned char off = duplicate ? 0 : gfx_offs[y ^ (sizey & flipy)][x ^ (sizex & flipx)];
        unsigned short code_final = (code + off) & 0x1FF;
        if (code_final >= 384)   // fuori dai 384 sprite decodificati: scarta
          continue;

        sprite_S *sp = &sprite[active_sprites++];
        sp->code = code_final & 0xFF;
        sp->color_block = (code_final >> 8) & 1;
        sp->color = color;
        sp->x = gal_x;
        sp->y = gal_y;
        sp->flags = flagsb & 3;   // variante flip della spritemap
      }
    }
  }
}

// sprite 16x16 3bpp (valori 0-7 impacchettati a nibble): trasparenza =
// colormap 0 (lookup 0xFF nel converter)
// sprite 16x16 3bpp (4bpp cells), color 0 transparent
void gaplus::blit_sprite(const blit::Strip &strip, unsigned char s) {
  unsigned short code = sprite[s].code | ((unsigned short)sprite[s].color_block << 8);
  const unsigned short *colors = cmap_sprites[sprite[s].color & 0x3F];
  const blit::Cells<uint32_t> cells = {sprites[code], 16, 16};
  blit::draw(strip, cells, sprite[s].x, sprite[s].y, sprite[s].flags & 3, colors,
             blit::opaqueByColor(colors, SPRITE_PENS));
}

// ============================================================================
// Video — tilemap 36x28 STATICA (tileaddr.h, stesso hw di galaga: NESSUNO
// scroll, 2 passate per le categorie di priorita' attr bit6, come mappy/
// todruaga ma senza lo scroll per colonna)
// ============================================================================

// color 0 is transparent in both passes (MAME configure_groups, pen lut
// 0x0F): the starfield shows through
void gaplus::blit_tile(const blit::Strip &strip, short row, char col, char prio) {
  unsigned short addr = tileaddr[row][col];
  unsigned char attr = memory[0x400 + addr];
  if (((attr >> 6) & 1) != prio) {
    return;
  }

  unsigned short tile_idx = memory[addr] + ((attr & 0x80) << 1);
  const unsigned short *colors = prio ? cmap_prio[attr & 0x3F] : cmap_tiles[attr & 0x3F];
  const blit::Cells<uint16_t> tile = {tiles[tile_idx], 8, 8};
  blit::draw(strip, tile, 8 * col, strip.top, FLIP_NONE, colors,
             blit::opaqueByColor(colors, TILE_PENS));
}

void gaplus::render_row(short row) {
  // stelle (sfondo, dietro tilemap+sprite, come starfield_render() MAME)
  if (starfield_control[0] & 1) {
    for (int i = 0; i < GAPLUS_NUM_STARS; i++) {
      if (star_col[i] == 0) continue;
      int gy = (int)star_x[i];
      if (gy < 8 * row || gy >= 8 * row + 8) continue;
      int gx = 223 - (int)star_y[i];
      if (gx < 0 || gx >= 224) continue;

      if (star_set[i] == 1 && starfield_control[2] != 0x85 && (i & 1) == 0) {
        unsigned v = starfield_framecount + i;
        int bit = ((v >> 3) & 1) ? 1 : 2;
        if ((v >> bit) & 1) continue;
      }

      frame_buffer[224 * (gy - 8 * row) + gx] = star_col[i];
    }
  }

  const blit::Strip strip = {frame_buffer, GAPLUS_WIDTH, (int16_t)(8 * row)};
  for (char col = 0; col < 28; col++) {
    blit_tile(strip, row, col, 0);
  }

  for (unsigned char s = 0; s < active_sprites; s++) {
    if ((sprite[s].y < 8 * (row + 1)) && ((sprite[s].y + 16) > 8 * row)) {
      blit_sprite(strip, s);
    }
  }

  for (char col = 0; col < 28; col++) {
    blit_tile(strip, row, col, 1);
  }
}

#endif // GAME_GAPLUS
