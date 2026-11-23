// ============================================================================
// SPINNERINO P4 - machines/motorace/motorace.cpp
//
// MotoRace USA (Irem 1983, Traverse USA / Zippy Race hardware)
// CPU: Z80 @ 3.072MHz main + M6803 @ 894KHz sound + 2x AY-3-8910
// Native raster 240x256 (x 8-247), shown ROT270: 256x240 landscape, road
// scrolling down. The panel is 16 px narrower: the playfield view pans
// with the player, the HUD stays, lines centred. Tile 8x8 3bpp, sprite
// 16x16, 64x32 tilemap, native horizontal scroll.
// ============================================================================
#include "motorace.h"
#include "../../emulation/input.h"

#include "../../catalog.h"
#ifdef GAME_MOTORACE

#include "motorace_rom.h"
#include "motorace_snd_rom.h"
#include "motorace_tilemap.h"
#include "motorace_spritemap.h"
#include "motorace_cmap.h"

motorace::motorace()
  : motorace_rom(motorace_rom_blob),
    motorace_snd_rom(motorace_snd_rom_blob),
    motorace_spritemap(motorace_spritemap_blob),
    motorace_tilemap(motorace_tilemap_blob) {
  rom_ptr = motorace_rom.data();
  snd_rom_ptr = motorace_snd_rom.data();
  tiles = motorace_tilemap.data();
  sprites = motorace_spritemap.data();
}

// ROM, video RAM and work RAM through the map; sprite RAM (smaller than a
// page) and I/O are left for ioRead / ioWrite
void motorace::start() {
  map.mapRead(0x0000, 0x7FFF, rom_ptr);
  map.mapRead(0x8000, 0x8FFF, memory + MR_MEM_VRAM);
  map.mapWrite(0x8000, 0x8FFF, memory + MR_MEM_VRAM);
  map.mapRead(0xE000, 0xEFFF, memory + MR_MEM_WORKRAM);
  map.mapWrite(0xE000, 0xEFFF, memory + MR_MEM_WORKRAM);
  selectCpu(0, map);
}

// ── Z80 memory read ──
unsigned char motorace::ioRead(unsigned short Addr) {
  if (Addr >= 0xC800 && Addr <= 0xC9FF)
    return memory[MR_MEM_SPRITES + (Addr - 0xC800)];

  if (Addr == 0xD000) {
    unsigned char keymask = input->buttons_get();
    unsigned char val = 0xFF;
    if (keymask & BUTTON_START) val &= ~0x01;
    if (keymask & BUTTON_COIN)  val &= ~0x08;
    return val;
  }
  if (Addr == 0xD001) {
    unsigned int keymask = input->buttons_get();
    unsigned char val = 0xFF;
    if (keymask & BUTTON_RIGHT) val &= ~0x01;
    if (keymask & BUTTON_LEFT)  val &= ~0x02;
    if (keymask & BUTTON_FIRE)  val &= ~0x20;  // accelerate
    if (keymask & (BUTTON_DOWN | BUTTON_B)) val &= ~0x80;  // brake
    return val;
  }
  if (Addr == 0xD002) return 0xFF;
  if (Addr == 0xD003) return MOTORACE_DSW1;
  if (Addr == 0xD004) return MOTORACE_DSW2;

  return 0xFF;
}

// ── Z80 memory write ──
void motorace::ioWrite(unsigned short Addr, unsigned char Value) {
  if (Addr == 0x9000) { scroll_x_low  = Value; return; }
  if (Addr == 0xA000) { scroll_x_high = Value; return; }

  if (Addr >= 0xC800 && Addr <= 0xC9FF) {
    memory[MR_MEM_SPRITES + (Addr - 0xC800)] = Value;
    return;
  }

  if (Addr == 0xD000) {
    sound_cmd = Value;
    if ((Value & 0x80) == 0)
      m6803_irq(&snd_cpu);
    return;
  }
  if (Addr == 0xD001) {
    flipscreen = Value & 1;
    if (!game_started && (Value & 0x02)) game_started = 1;
    return;
  }
}

// ============================================================================
// M6803 Sound CPU (Irem M52 sound board)
// ============================================================================
motorace *g_motorace_instance = nullptr;

static uint8_t motorace_snd_read(uint16_t addr)            { return g_motorace_instance->snd_read(addr); }
static void    motorace_snd_write(uint16_t addr, uint8_t v){ g_motorace_instance->snd_write(addr, v); }
static uint8_t motorace_snd_port_read(uint8_t port)        { return g_motorace_instance->snd_port_read(port); }
static void    motorace_snd_port_write(uint8_t port, uint8_t v){ g_motorace_instance->snd_port_write(port, v); }

void motorace::init(Input *inp, unsigned short *fb, sprite_S *sb, unsigned char *mb) {
  machineBase::init(inp, fb, sb, mb);
  g_motorace_instance = this;
}

void motorace::reset() {
  machineBase::reset();
  scroll_x_low = 0;
  scroll_x_high = 0;
  flipscreen = 0;
  boot_frames = 0;
  sound_cmd = 0;
  snd_port1 = 0;
  snd_port2 = 0;
  memset(ay_addr, 0, sizeof(ay_addr));
  memset(ay_regs, 0, sizeof(ay_regs));

  g_motorace_instance = this;
  m6803_ext_read_fn   = motorace_snd_read;
  m6803_ext_write_fn  = motorace_snd_write;
  m6803_port_read_fn  = motorace_snd_port_read;
  m6803_port_write_fn = motorace_snd_port_write;

  m6803_reset(&snd_cpu);
  snd_cpu.irq_pending = 1;  // MAME: IRQ asserted at reset
}

uint8_t motorace::snd_read(uint16_t addr) {
  if (addr == 0x0800) return sound_cmd;
  if (addr >= 0xC000)
    return snd_rom_ptr[addr - 0xC000];
  return 0xFF;
}

void motorace::snd_write(uint16_t addr, uint8_t val) {
  if (addr == 0x0800) {
    if ((sound_cmd & 0x80) != 0) snd_cpu.irq_pending = 0;
    return;
  }
  // ADPCM (MSM5205, non emulato)
}

uint8_t motorace::snd_port_read(uint8_t port) {
  if (port == 1) {
    if (snd_port2 & 0x08) {
      unsigned char reg = ay_addr[0] & 0x0F;
      if (reg == 14) return sound_cmd;
      return ay_regs[0][reg];
    }
    if (snd_port2 & 0x10)
      return ay_regs[1][ay_addr[1] & 0x0F];
    return 0xFF;
  }
  if (port == 2) return 0x00;
  return 0xFF;
}

void motorace::snd_port_write(uint8_t port, uint8_t val) {
  if (port == 1) { snd_port1 = val; return; }
  if (port == 2) {
    if ((snd_port2 & 0x01) && !(val & 0x01)) {
      if (snd_port2 & 0x04) {
        if (snd_port2 & 0x08) ay_addr[0] = snd_port1 & 0x0F;
        if (snd_port2 & 0x10) ay_addr[1] = snd_port1 & 0x0F;
      } else {
        if (snd_port2 & 0x08) {
          unsigned char reg = ay_addr[0] & 0x0F;
          ay_regs[0][reg] = snd_port1;
          if (reg < 14) soundregs[reg] = snd_port1;
        }
        if (snd_port2 & 0x10) {
          unsigned char reg = ay_addr[1] & 0x0F;
          ay_regs[1][reg] = snd_port1;
          if (reg < 14) soundregs[16 + reg] = snd_port1;
        }
      }
      m6803_internal_ram[0x3D] = 1;
    }
    snd_port2 = val;
    return;
  }
}

// ── Z80 + M6803 frame execution ──
void motorace::run_frame(void) {
  selectCpu(0, map);
  for (int i = 0; i < INST_PER_FRAME; i++) {
    StepZ80(&cpu[0]); StepZ80(&cpu[0]);
    StepZ80(&cpu[0]); StepZ80(&cpu[0]);
    if (i == INST_PER_FRAME - 1) {
      publish_video();
      IntZ80(&cpu[0], INT_IRQ);
    }
  }

  // M6803 batch: ~14900 cycles per frame (894 KHz / 60 fps)
  static int nmi_cycle_cnt = 0;
  int snd_budget = 14900;
  while (snd_budget > 0) {
    int cyc = m6803_step(&snd_cpu);
    snd_budget -= cyc;
    nmi_cycle_cnt += cyc;
    if (nmi_cycle_cnt >= 224) {
      nmi_cycle_cnt -= 224;
      m6803_nmi(&snd_cpu);
    }
    uint16_t old_tc = snd_cpu.timer_counter;
    snd_cpu.timer_counter += cyc;
    if (snd_cpu.timer_counter < old_tc) snd_cpu.tcsr |= 0x20;
    if (old_tc <= snd_cpu.timer_output_compare &&
        snd_cpu.timer_counter >= snd_cpu.timer_output_compare)
      snd_cpu.tcsr |= 0x40;
  }

  // Attract mode never writes the game-start bit: stop the boot fast-forward
  // after the self test, else attract runs unthrottled.
  if (!game_started && ++boot_frames >= 120) game_started = 1;
}

// First tilemap column of the window a tilemap row shows
int motorace::window_col(int row, int scroll) {
  return row < SCROLL_ROWS ? (scroll >> 3) & (MAP_COLS - 1) : 0;
}

void motorace::publish_video(void) {
  vblank.publish([this](VideoState &v) {
    v.scroll = scroll_x_low + (scroll_x_high << 8);
    for (int row = 0; row < MAP_ROWS; row++) {
      unsigned char *dst = v.tiles[row];
      int first = window_col(row, v.scroll);
      for (int c = 0; c < WINDOW_COLS; c++) {
        int tile_index = row * MAP_COLS + ((first + c) & (MAP_COLS - 1));
        dst[2 * c]     = memory[MR_MEM_VRAM + 2 * tile_index];
        dst[2 * c + 1] = memory[MR_MEM_VRAM + 2 * tile_index + 1];
      }
    }
    memcpy(v.sprites, &memory[MR_MEM_SPRITES], sizeof(v.sprites));
    v.player = memory[MR_MEM_WORKRAM + PLAYER_X];
  });
}

// ── Sprite list in panel coordinates (ROT270: panel x = native y - pan,
// panel y = 256 - native x) ──
void motorace::prepare_frame(void) {
  vblank.read(video);

  // keep the player in the middle of the view, as far as the playfield goes
  pan = video.player - VIEW_W / 2;
  if (pan < 0) {
    pan = 0;
  }
  if (pan > MAX_PAN) {
    pan = MAX_PAN;
  }

  active_sprites = 0;
  for (int offs = 0x1FF; offs >= 0; offs -= 4) {
    const unsigned char *spr_base = &video.sprites[offs - 3];

    unsigned char sy_raw = spr_base[0];
    unsigned char attr   = spr_base[1];
    unsigned char code   = spr_base[2];
    unsigned char sx_raw = spr_base[3];

    if (sy_raw == 0 && sx_raw == 0) {
      continue;
    }

    int native_x = ((sx_raw + 8) & 0xFF) - 8;
    int native_y = 240 - sy_raw;

    struct sprite_S spr;
    spr.code  = code;
    spr.color = attr & 0x0F;
    spr.x = native_y - pan;
    spr.y = TOP_LINE + VIS_X_MAX - SPRITE_SIZE + 1 - native_x;
    spr.flags = ((attr & 0x40) ? FLIP_ROWS : 0) | ((attr & 0x80) ? FLIP_PIXELS : 0);

    // sprites never cover the HUD (native y 192-255)
    if (spr.x <= -SPRITE_SIZE || spr.x >= VIEW_W) {
      continue;
    }
    sprite[active_sprites++] = spr;
    if (active_sprites >= 124) {
      break;
    }
  }
}

static constexpr int MOTORACE_STRIP_W = 240;

// ============================================================================
// Panel line = one native column (ROT270): native x = 247 - screen line,
// tilemap row = screen tile column. Tilemap rows 0-23 scroll, rows 24-31 are
// the fixed HUD. Tiles are stored rotated (romconv): row r of a stored tile
// is native column 7 - r, so a strip shows rows of up to two tiles per
// column when the scroll is not a multiple of 8. Colour 15 tiles (tunnels)
// of the playfield go to front[]: their pens 6, 7 cover sprites.
// ============================================================================
int motorace::draw_tiles(const blit::Strip &strip, short strip_index) {
  blit::Strip view = strip;
  view.right = VIEW_W;
  int fronts = 0;
  int native_x = VIS_X_MAX - strip_index * 8;  // strip line 0

  for (int col = 0; col < MAP_ROWS; col++) {
    bool hud = col >= SCROLL_ROWS;
    int x = col * 8 - (hud ? PLAYFIELD_W - VIEW_W : pan);
    int map_x = (native_x + (hud ? 0 : video.scroll)) & (MAP_W - 1);
    int first_col = window_col(col, video.scroll);

    // lines [line, line + n): rows 7 - (map_x & 7) .. 7 of one tile
    for (int line = 0; line < blit::LINES;) {
      int n = (map_x & 7) + 1;
      if (n > blit::LINES - line) {
        n = blit::LINES - line;
      }
      int w = ((map_x >> 3) - first_col) & (MAP_COLS - 1);
      const unsigned char *tile = &video.tiles[col][2 * w];
      unsigned char attr = tile[1];
      int code = tile[0] + ((attr & 0xC0) << 2);
      // TILE_FLIPXY: 0x20 flips native x (rows), 0x10 native y (pixels)
      uint8_t flip = ((attr & 0x20) ? FLIP_ROWS : 0) | ((attr & 0x10) ? FLIP_PIXELS : 0);
      uint8_t first = 7 - (map_x & 7);
      const unsigned short *pal = motorace_char_cmap[attr & 0x0F];
      const blit::Cells<uint32_t> cells = {tiles[code], 8, 8};
      blit::rows(hud ? strip : view, cells, x, line, first, n, flip, pal, blit::ALL);

      if (!hud && (attr & 0x0F) == TUNNEL_COLOR && x < VIEW_W && x + 8 > 0) {
        Front &f = front[fronts++];
        f.x = x;
        f.code = code;
        f.line = line;
        f.first = first;
        f.n = n;
        f.flip = flip;
      }
      line += n;
      map_x = (map_x - n) & (MAP_W - 1);
    }
  }
  return fronts;
}

// 240 screen lines centred on the 288 line panel, strips 3-32
void motorace::render_row(short row) {
  short strip_index = row - TOP_LINE / 8;
  if (strip_index < 0 || strip_index >= SCREEN_LINES / 8) {
    return;
  }

  const blit::Strip strip(frame_buffer, MOTORACE_STRIP_W, 8 * row);
  int fronts = draw_tiles(strip, strip_index);

  // sprites never cover the HUD
  blit::Strip view = strip;
  view.right = VIEW_W;
  bool drawn = false;
  for (unsigned char s = 0; s < active_sprites; s++) {
    const sprite_S &spr = sprite[s];
    if (spr.y + SPRITE_SIZE <= view.top || spr.y >= view.top + blit::LINES) {
      continue;
    }
    // stored rotated as the tiles: row r is native column 15 - r
    const blit::Cells<uint32_t> cells = {sprites[spr.code], SPRITE_SIZE, SPRITE_SIZE};
    blit::draw(view, cells, spr.x, spr.y, spr.flags, motorace_spr_cmap[spr.color], blit::SKIP_PEN0);
    drawn = true;
  }

  if (!drawn) {
    return;
  }
  for (int i = 0; i < fronts; i++) {
    const Front &f = front[i];
    const blit::Cells<uint32_t> cells = {tiles[f.code], 8, 8};
    blit::rows(view, cells, f.x, f.line, f.first, f.n, f.flip, motorace_char_cmap[TUNNEL_COLOR],
               TUNNEL_PENS);
  }
}

const Logo &motorace::logo(void) {
  return motorace_logo;
}

#endif // GAME_MOTORACE
