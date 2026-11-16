#include "../../catalog.h"
#if defined(GAME_MAPPY) || defined(GAME_TODRUAGA) || defined(GAME_DIGDUG2) || defined(GAME_MOTOS)

#include "namco_superpac_board.h"

namespace {

// 56XX/58XX input bits, active low
constexpr uint8_t SP_IN_UP = 0x01, SP_IN_RIGHT = 0x02, SP_IN_DOWN = 0x04, SP_IN_LEFT = 0x08;
constexpr uint8_t SP_IN_COIN1 = 0x01;
constexpr uint8_t SP_IN_BUTTON1 = 0x01, SP_IN_START1 = 0x04;

constexpr uint16_t SP_SPRITE_TAB1 = 0x1780;
constexpr uint16_t SP_SPRITE_TAB2 = 0x1F80;
constexpr uint16_t SP_SPRITE_TAB3 = 0x2780;

constexpr uint16_t SP_VRAM_WATCH_END = 0x07ff;  // main writes here start the game

// CPU interleave (do not raise without DEBUG_TIMING: run_frame over 16.6 ms
// drops frames)
constexpr int SP_SLICES = 1600;

constexpr uint8_t SP_LDA_EXT_LEN = 3, SP_LDA_DIR_LEN = 2;

constexpr int16_t SP_WIDTH = 224;   // frame_buffer row
constexpr uint8_t SP_TILE_PENS = 4, SP_SPRITE_PENS = 16;

}  // namespace

namcoSuperPacBoard::namcoSuperPacBoard(const Board &b)
    : board(b),
      romMainAsset(b.romMain),
      romSubAsset(b.romSub),
      tilemapAsset(b.tilemap),
      spritesAsset(b.sprites),
      colormapSpritesAsset(b.colormapSprites) {
  // rule D7: every unpack before the emulation task starts, ROMs first
  romMainAsset.data();
  romSubAsset.data();
  tiles = tilemapAsset.data();
  cmap_sprites = colormapSpritesAsset.data();
  sprites = spritesAsset.data();
  maps = Arena::create<CpuMaps>();
}

// ============================================================================
// Reset
// ============================================================================

void namcoSuperPacBoard::reset() {
  machineBase::reset();

  main_irq_mask = sub_irq_mask = 0;
  wsg_enable = 0;
  sub_reset = 1;          // mainlatch Q5=0 at power-on: sub CPU held in reset
  io_reset = 1;           // mainlatch Q4=0: namcoio held in reset
  scroll = 0;
  dipmux_sel = 0;

  io_chips_reset();

  map_cpus();
  m6809_reset_map(&main_cpu, maps->main.pages());
  m6809_reset_map(&sub_cpu, maps->sub.pages());
}

// Plain RAM and ROM of both CPUs; the handlers keep I/O, the latch and
// the VRAM writes until the game started. The shared RAM page starts with
// the WSG registers, which renderAudio reads from there.
void namcoSuperPacBoard::map_cpus(void) {
  uint8_t *shared = memory + NAMCO_SUPERPAC_SHARED_OFF;

  MemMap &m = maps->main;
  m.mapRead(0x0000, 0x27ff, memory);
  m.mapWrite(SP_VRAM_WATCH_END + 1, 0x27ff, memory + SP_VRAM_WATCH_END + 1);
  m.mapRead(0x4000, 0x43ff, shared);
  m.mapWrite(0x4000, 0x43ff, shared);
  m.mapRead(board.mainRomBase, 0xffff, romMainAsset.data());

  MemMap &s = maps->sub;
  s.mapRead(0x0000, 0x03ff, shared);
  s.mapWrite(0x0000, 0x03ff, shared);
  s.mapRead(0xe000, 0xffff, romSubAsset.data());
}

void namcoSuperPacBoard::io_chips_reset(void) {
  io[0].reset();
  io[1].reset();
}

// ============================================================================
// Mainlatch LS259 (main 0x5000-0x500F, sub 0x2000-0x200F, A0 = data)
// ============================================================================

void namcoSuperPacBoard::mainlatch_w(uint16_t addr) {
  unsigned char v = addr & 1;

  switch ((addr >> 1) & 7) {
    case 0:   // sub CPU irq mask; mask->0 = acknowledge (CLEAR_LINE in MAME)
      sub_irq_mask = v;
      if (!v) {
        sub_cpu.irq_pending = 0;
      }
      break;
    case 1:   // main CPU irq mask
      main_irq_mask = v;
      if (!v) {
        main_cpu.irq_pending = 0;
      }
      break;
    case 2:   // flip screen: ignored (upright only)
      break;
    case 3:   // WSG 15XX sound enable
      wsg_enable = v;
      break;
    case 4:   // !reset of both namcoio
      if (!v && !io_reset) {
        io_chips_reset();
      }
      io_reset = !v;
      break;
    case 5:   // !reset of the sub CPU: leaving it restarts from the vector
      if (v && sub_reset) {
        m6809_reset_map(&sub_cpu, maps->sub.pages());
      }
      sub_reset = !v;
      break;
  }
}

// ============================================================================
// M6809 bus: I/O only, RAM and ROM are in the maps
// ============================================================================

unsigned char namcoSuperPacBoard::m6809_read(m6809_state *s, uint16_t addr) {
  if (s == &main_cpu && (addr & 0xFFE0) == 0x4800) {   // namcoio 0/1: 4 bit, high bits 1
    return io[(addr >> 4) & 1].read(addr);
  }
  return 0xFF;
}

void namcoSuperPacBoard::m6809_write(m6809_state *s, uint16_t addr, uint8_t val) {
  if (s == &sub_cpu) {
    if ((addr & 0xFFF0) == 0x2000) {
      mainlatch_w(addr);
    }
    return;
  }

  if (addr <= SP_VRAM_WATCH_END) {
    memory[addr] = val;
    // first character in VRAM: boot done, VRAM writes go to the map
    if (val != 0) {
      game_started = 1;
      maps->main.mapWrite(0x0000, SP_VRAM_WATCH_END, memory);
    }
    return;
  }

  if ((addr & 0xF800) == 0x3800) {        // scroll_w: value = offset >> 3
    scroll = (addr >> 3) & 0xFF;
    return;
  }

  if ((addr & 0xFFE0) == 0x4800) {        // namcoio: 4 bit RAM
    io[(addr >> 4) & 1].write(addr, val);
    return;
  }

  if ((addr & 0xFFF0) == 0x5000) {
    mainlatch_w(addr);
    return;
  }

  // 0x8000 = watchdog: ignored
}

unsigned char namcoSuperPacBoard::m6809_read_opcode(m6809_state *s, uint16_t addr) {
  return m6809_read(s, addr);
}

// ============================================================================
// Frame loop: fine main/sub interleave + vblank
// ============================================================================

// true while the next pass of the wait loop loops again: PC on the LDA, or
// on the BEQ with Z set (A loaded 0), and the flag still 0
bool namcoSuperPacBoard::poll_idle(m6809_state &cpu, const IdleLoop &loop) {
  const uint8_t lda_len = loop.mode == DIRECT ? SP_LDA_DIR_LEN : SP_LDA_EXT_LEN;
  const bool on_beq = cpu.PC == loop.pc + lda_len && (cpu.CC & M6809_CC_Z);
  if (cpu.PC != loop.pc && !on_beq) {
    return false;
  }
  const uint16_t flag = loop.mode == DIRECT ? (cpu.DP << 8) | (loop.flag & 0xFF) : loop.flag;
  return !m6809_peek(&cpu, flag);
}

void namcoSuperPacBoard::run_frame(void) {
  for (int i = 0; i < SP_SLICES; i++) {
    // per slice: the other CPU can set the flag mid-frame
    const bool main_idle = poll_idle(main_cpu, board.mainIdle);
    const bool sub_idle = sub_reset || poll_idle(sub_cpu, board.subIdle);
    if (main_idle && sub_idle) {
      break;
    }

    if (!main_idle) {
      m6809_step(&main_cpu, 4);
    }
    if (!sub_idle) {
      m6809_step(&sub_cpu, 4);
    }
  }

  // latch render input before the vblank IRQ handler rewrites it
  vblank.publish([this](VideoState &v) {
    memcpy(v.tab1, &memory[SP_SPRITE_TAB1], sizeof(v.tab1));
    memcpy(v.tab2, &memory[SP_SPRITE_TAB2], sizeof(v.tab2));
    memcpy(v.tab3, &memory[SP_SPRITE_TAB3], sizeof(v.tab3));
    v.scroll = scroll;
  });

  // vblank: IRQs if enabled by the mainlatch, then the namcoio run the
  // command left in their RAM (MAME: 50 us after vblank)
  if (main_irq_mask) {
    m6809_irq(&main_cpu);
  }

  if (sub_irq_mask && !sub_reset) {
    m6809_irq(&sub_cpu);
  }

  if (io_reset) {
    return;
  }

  // only chip 1 drives the DIP multiplexer (LS157 select)
  const auto in0 = [this](uint8_t p) { return io_in(0, p); };
  const auto in1 = [this](uint8_t p) { return io_in(1, p); };
  const auto noSel = [](uint8_t) {};
  const auto dipSel = [this](uint8_t v) { dipmux_sel = v; };
  if (board.chip0 == IO_56XX) {
    io[0].run56(in0, noSel);
  } else {
    io[0].run58(in0, noSel);
  }
  if (board.chip1 == IO_56XX) {
    io[1].run56(in1, dipSel);
  } else {
    io[1].run58(in1, dipSel);
  }
}

// ============================================================================
// Namco custom I/O (MAME namcoio.cpp). 4 bit ports, active low.
// chip 0: 0=COINS 1=P1 2=P2 3=BUTTONS; chip 1: 0=dipmux(DSW2) 1/2=DSW1 3=DSW0
// ============================================================================

uint8_t namcoSuperPacBoard::stickPort(unsigned int keys) const {
  uint8_t v = 0x0F;
  if (board.stick == STICK_4WAY && (keys & BUTTON_UP)) {
    v &= ~SP_IN_UP;
  }
  if (keys & BUTTON_RIGHT) {
    v &= ~SP_IN_RIGHT;
  }
  if (board.stick == STICK_4WAY && (keys & BUTTON_DOWN)) {
    v &= ~SP_IN_DOWN;
  }
  if (keys & BUTTON_LEFT) {
    v &= ~SP_IN_LEFT;
  }
  return v;
}

uint8_t namcoSuperPacBoard::dipPort(uint8_t port) {
  switch (port) {
    case 0:
      return (dipmux_sel ? (board.dsw2 >> 4) : board.dsw2) & 0x0F;
    case 1:
    case 2: {
      const bool demoOff = board.dsw1DemoSounds && input->demoSoundsOff();
      const uint8_t dsw1 = board.dsw1 & ~(demoOff ? board.dsw1DemoSounds : 0);
      return (port == 1 ? dsw1 : dsw1 >> 4) & 0x0F;
    }
    case 3:
      return board.dsw0 & 0x0F;
  }
  return 0x0F;
}

uint8_t namcoSuperPacBoard::io_in(uint8_t chip, uint8_t port) {
  if (chip == 1) {
    return dipPort(port);
  }

  const unsigned int keys = input->buttons_get();
  uint8_t v = 0x0F;
  switch (port) {
    case 0:   // COINS: bit0 coin1, bit1 coin2, bit3 service
      if (keys & BUTTON_COIN) {
        v &= ~SP_IN_COIN1;
      }
      break;
    case 1:   // P1 stick
      v = stickPort(keys);
      break;
    case 2:   // P2 (cocktail): not connected
      break;
    case 3:   // BUTTONS: bit0 button1, bit2 start1, bit3 start2
      if (keys & BUTTON_FIRE) {
        v &= ~SP_IN_BUTTON1;
      }
      if (keys & BUTTON_START) {
        v &= ~SP_IN_START1;
      }
      break;
  }
  return v;
}

// ============================================================================
// Video: sprites
// MAME coordinates (X horizontal 0..287, Y vertical 0..223) -> galagino:
//   gal_y = mame_x, gal_x = 223 - mame_y -> 16x16 top at 208 - sy
// Flip bits: (mame_flipy << 1) | mame_flipx = tab3 & 3
// ============================================================================

void namcoSuperPacBoard::prepare_frame(void) {
  static const unsigned char gfx_offs[2][2] = { { 0, 1 }, { 2, 3 } };

  vblank.read(video);

  active_sprites = 0;
  for (int offs = 0; offs < SPRITE_TAB_SIZE && active_sprites < 124; offs += 2) {
    if (video.tab3[offs + 1] & 2) {   // bit1 = disable
      continue;
    }

    unsigned char code  = video.tab1[offs];
    unsigned char color = video.tab1[offs + 1] & board.spriteColorMask;
    unsigned char flags = video.tab3[offs];
    unsigned char flipx = flags & 1;
    unsigned char flipy = (flags >> 1) & 1;
    unsigned char sizex = (flags >> 2) & 1;   // doubles along mame X = gal Y
    unsigned char sizey = (flags >> 3) & 1;   // doubles along mame Y = gal X

    int sx = video.tab2[offs + 1] + 0x100 * (video.tab3[offs + 1] & 1) - 40;
    int sy = 256 - video.tab2[offs] + 1;

    code &= ~sizex;
    code &= ~(sizey << 1);
    sy -= 16 * sizey;
    sy = (sy & 0xFF) - 32;

    // each 16x16 cell of the (up to 2x2) block becomes one galagino sprite
    for (unsigned char y = 0; y <= sizey; y++) {
      for (unsigned char x = 0; x <= sizex; x++) {
        short gal_x = 208 - (sy + 16 * y);
        short gal_y = sx + 16 * x;
        if (gal_x <= -16 || gal_x >= SP_WIDTH || gal_y <= -16 || gal_y >= 288) {
          continue;
        }

        sprite_S *sp = &sprite[active_sprites++];
        sp->code  = (code + gfx_offs[y ^ (sizey & flipy)][x ^ (sizex & flipx)]) & board.spriteCodeMask;
        sp->color = color;
        sp->x     = gal_x;
        sp->y     = gal_y;
        sp->flags = flags & 3;
      }
    }
  }
}

// sprite 16x16 4bpp cells, color 0 transparent
void namcoSuperPacBoard::blit_sprite(const blit::Strip &strip, unsigned char s) {
  const unsigned short *colors = cmap_sprites[sprite[s].color];
  const blit::Cells<uint32_t> cells = {sprites[sprite[s].code], 16, 16};
  blit::draw(strip, cells, sprite[s].x, sprite[s].y, sprite[s].flags & 3, colors,
             blit::opaqueByColor(colors, SP_SPRITE_PENS));
}

// ============================================================================
// Video: tilemap 36 columns x 60 rows (MAME mappy_tilemap_scan). Strip row
// (0..35) = hw column; hw columns 0, 1, 34, 35 are the fixed score bars, the
// others scroll along the galagino X axis by "scroll" pixels. prio = second
// pass over the sprites for tiles with attribute bit 6 (tiles_prio colors,
// color 0 transparent).
// ============================================================================

void namcoSuperPacBoard::blit_tile(const blit::Strip &strip, unsigned short idx, short x,
                                   char prio) {
  unsigned char attr = memory[0x800 + idx];
  if (prio && !(attr & 0x40)) {
    return;
  }

  const unsigned short *colors = prio ? board.cmapPrio[attr & 0x3F] : board.cmapTiles[attr & 0x3F];
  const uint16_t opaque = prio ? blit::opaqueByColor(colors, SP_TILE_PENS) : blit::ALL;
  const blit::Cells<uint16_t> tile = {tiles[memory[idx]], 8, 8};
  blit::draw(strip, tile, x, strip.top, FLIP_NONE, colors, opaque);
}

void namcoSuperPacBoard::render_tiles(const blit::Strip &strip, short row, char prio) {
  int colp = row - 2;   // mappy_tilemap_scan "col -= 2"

  if (row < 2 || row > 33) {
    // fixed columns: special indexing at 0x780-0x7FF, no scroll
    for (unsigned char rt = 0; rt < 28; rt++) {
      unsigned short idx = ((rt + 2) & 0x0F) + (rt & 0x10) + ((colp & 3) << 5) + 0x780;
      blit_tile(strip, idx, 216 - 8 * rt, prio);
    }
    return;
  }

  // scrolling 32x60 part: hw row rt at gal_x = 216 - 8*rt + scroll (mod 480),
  // 29 tiles cover the 224 px
  unsigned char rt0 = video.scroll >> 3;
  short fine = video.scroll & 7;
  for (unsigned char k = 0; k < 29; k++) {
    unsigned char rt = rt0 + k;
    if (rt >= 60) {
      rt -= 60;
    }
    short x = 216 - 8 * k + fine;
    if (x <= -8 || x >= SP_WIDTH) {
      continue;
    }
    blit_tile(strip, (rt << 5) + colp, x, prio);
  }
}

void namcoSuperPacBoard::render_row(short row) {
  const blit::Strip strip = {frame_buffer, SP_WIDTH, (int16_t)(8 * row)};
  render_tiles(strip, row, 0);

  for (unsigned char s = 0; s < active_sprites; s++) {
    if ((sprite[s].y < 8 * (row + 1)) && ((sprite[s].y + 16) > 8 * row)) {
      blit_sprite(strip, s);
    }
  }

  render_tiles(strip, row, 1);
}

#endif  // Super Pac-Man board games
