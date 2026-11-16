// ============================================================================
// machines/mpatrol/mpatrol.cpp
//
// Moon Patrol (Irem 1982, M52 hardware), MAME irem/m52.cpp.
// CPU: Z80 @ 3.072 MHz main + M6803 @ 894 kHz sound + 2x AY-3-8910.
// ROT0, visible 240x252: native column == frame_buffer column, native line l
// goes to galagino row l + FIRST_ROW. Layers: 3 parallax bitmaps (mountains,
// hills, city), 32x32 char layer (bottom quarter scrolls), 16x16 sprites.
// ============================================================================
#include "mpatrol.h"
#include "../../emulation/input.h"

#include "../../catalog.h"
#ifdef GAME_MPATROL

#include "mpatrol_rom.h"
#include "mpatrol_snd_rom.h"
#include "mpatrol_tilemap.h"
#include "mpatrol_spritemap.h"
#include "mpatrol_bg.h"
#include "mpatrol_cmap.h"

using namespace mpatrol_video;


mpatrol::mpatrol()
  : mpatrol_rom(mpatrol_rom_blob),
    mpatrol_snd_rom(mpatrol_snd_rom_blob),
    mpatrol_tilemap(mpatrol_tilemap_blob),
    mpatrol_spritemap(mpatrol_spritemap_blob),
    mpatrol_bg(mpatrol_bg_blob) {
  rom_ptr = mpatrol_rom.data();
  snd_rom_ptr = mpatrol_snd_rom.data();
  tiles = mpatrol_tilemap.data();
  sprites = mpatrol_spritemap.data();
  bgs = mpatrol_bg.data();
}

// ── Z80 ──

// ROM, video and work RAM; sprite RAM is write only, 1 KB mirrored at
// c800 and cc00. Protection and I/O stay with ioRead / ioWrite.
void mpatrol::start() {
  map.mapRead(0x0000, 0x3fff, rom_ptr);
  map.mapRead(0x8000, 0x87ff, memory + MP_MEM_VRAM);
  map.mapWrite(0x8000, 0x87ff, memory + MP_MEM_VRAM);
  map.mapWrite(0xc800, 0xcbff, memory + MP_MEM_SPRITES);
  map.mapWrite(0xcc00, 0xcfff, memory + MP_MEM_SPRITES);
  map.mapRead(0xe000, 0xe7ff, memory + MP_MEM_WORK);
  map.mapWrite(0xe000, 0xe7ff, memory + MP_MEM_WORK);
  selectCpu(0, map);
}

unsigned char mpatrol::ioRead(unsigned short Addr) {
  if (Addr >= 0x8800 && Addr < 0x9000) { return protection(bg1x); }
  if (Addr >= 0xd000 && Addr < 0xd800) {
    unsigned int keys = input->buttons_get();
    uint8_t v = 0xff;
    switch (Addr & 7) {
      case 0:  // IN0
        if (keys & BUTTON_START) { v &= ~0x01; }
        if (keys & BUTTON_COIN) { v &= ~0x08; }
        return v;
      case 1:  // IN1
        if (keys & BUTTON_RIGHT) { v &= ~0x01; }
        if (keys & BUTTON_LEFT) { v &= ~0x02; }
        if (keys & (BUTTON_UP | BUTTON_B)) { v &= ~0x20; }  // jump (BUTTON2): UP on GPIO
        if (keys & BUTTON_FIRE) { v &= ~0x80; }  // fire (BUTTON1)
        return v;
      case 3: return MPATROL_DSW1;
      case 4: return MPATROL_DSW2;
      default: return 0xff;  // IN2 (cocktail), unmapped
    }
  }
  return 0xff;
}

void mpatrol::ioWrite(unsigned short Addr, unsigned char Value) {
  if (Addr >= 0xd000 && Addr < 0xd800) {
    if ((Addr & 3) == 0) {
      sound_cmd = Value;
      if (!(Value & 0x80)) { m6803_irq(&snd_cpu); }
    } else if ((Addr & 3) == 1) {
      // flip screen + coin counters; flip ignored (upright cabinet)
      game_started = 1;
    }
  }
}

void mpatrol::outZ80(unsigned short Port, unsigned char Value) {
  switch (Port & 0xe0) {
    case 0x00: scroll = Value; break;
    case 0x40: bg1x = Value; break;
    case 0x60: bg1y = Value; break;
    case 0x80: bg2x = Value; break;
    case 0xa0: bg2y = Value; break;
    case 0xc0: bgctl = Value; break;
  }
}

// ── M6803 sound CPU (Irem M52 small sound map) ──

static mpatrol *g_mpatrol_instance = nullptr;

static uint8_t mpatrol_snd_read(uint16_t addr)              { return g_mpatrol_instance->snd_read(addr); }
static void    mpatrol_snd_write(uint16_t addr, uint8_t v)  { g_mpatrol_instance->snd_write(addr, v); }
static uint8_t mpatrol_snd_port_read(uint8_t port)          { return g_mpatrol_instance->snd_port_read(port); }
static void    mpatrol_snd_port_write(uint8_t port, uint8_t v) { g_mpatrol_instance->snd_port_write(port, v); }

void mpatrol::init(Input *inp, unsigned short *fb, sprite_S *sb, unsigned char *mb) {
  machineBase::init(inp, fb, sb, mb);
  g_mpatrol_instance = this;
}

void mpatrol::reset() {
  machineBase::reset();
  scroll = bg1x = bg1y = bg2x = bg2y = bgctl = 0;
  sound_cmd = 0;
  snd_port1 = 0;
  snd_port2 = 0;
  nmi_cycle_cnt = 0;
  memset(ay_addr, 0, sizeof(ay_addr));
  memset(ay_regs, 0, sizeof(ay_regs));

  g_mpatrol_instance = this;
  m6803_ext_read_fn   = mpatrol_snd_read;
  m6803_ext_write_fn  = mpatrol_snd_write;
  m6803_port_read_fn  = mpatrol_snd_port_read;
  m6803_port_write_fn = mpatrol_snd_port_write;

  m6803_reset(&snd_cpu);
  snd_cpu.irq_pending = 1;  // MAME: IRQ asserted at reset (latch 0)
}

// global_mask 0x7fff: ROM mp-s1 at 0x7000-0x7fff (vectors at 0xfff0 read 0x7ff0)
uint8_t mpatrol::snd_read(uint16_t addr) {
  addr &= 0x7fff;
  if (addr >= 0x7000) { return snd_rom_ptr[addr - 0x7000]; }
  return 0xff;
}

void mpatrol::snd_write(uint16_t addr, uint8_t val) {
  addr &= 0x7fff;
  if (addr >= 0x1000 && addr < 0x2000) {  // IRQ ack
    if (sound_cmd & 0x80) { snd_cpu.irq_pending = 0; }
  }
  // 0x0000-0x0fff: MSM5205 data, game only writes silence (not emulated)
}

uint8_t mpatrol::snd_port_read(uint8_t port) {
  if (port == 1) {
    if (snd_port2 & 0x08) {
      uint8_t reg = ay_addr[0] & 0x0f;
      if (reg == 14) { return sound_cmd; }  // AY 45M port A = command latch
      return ay_regs[0][reg];
    }
    if (snd_port2 & 0x10) { return ay_regs[1][ay_addr[1] & 0x0f]; }
    return 0xff;
  }
  if (port == 2) { return 0x00; }
  return 0xff;
}

// Port 2 b0 falling edge latches port 1 into the AY selected by b3/b4;
// b2 picks address (1) or data (0).
void mpatrol::snd_port_write(uint8_t port, uint8_t val) {
  if (port == 1) { snd_port1 = val; return; }
  if (port != 2) { return; }
  if ((snd_port2 & 0x01) && !(val & 0x01)) {
    if (snd_port2 & 0x04) {
      if (snd_port2 & 0x08) { ay_addr[0] = snd_port1 & 0x0f; }
      if (snd_port2 & 0x10) { ay_addr[1] = snd_port1 & 0x0f; }
    } else {
      if (snd_port2 & 0x08) {
        uint8_t reg = ay_addr[0] & 0x0f;
        ay_regs[0][reg] = snd_port1;
        if (reg < 14) { soundregs[reg] = snd_port1; }
      }
      if (snd_port2 & 0x10) {
        uint8_t reg = ay_addr[1] & 0x0f;
        ay_regs[1][reg] = snd_port1;
        if (reg < 14) { soundregs[16 + reg] = snd_port1; }
      }
    }
  }
  snd_port2 = val;
}

// ── frame ──

void mpatrol::run_frame(void) {
  selectCpu(0, map);
  for (int i = 0; i < INST_PER_FRAME; i++) {
    StepZ80(&cpu[0]); StepZ80(&cpu[0]);
    StepZ80(&cpu[0]); StepZ80(&cpu[0]);
    if (i == INST_PER_FRAME - 1) {
      vblank.publish([this](VideoState &s) {
        memcpy(s.vram, memory + MP_MEM_VRAM, sizeof(s.vram));
        memcpy(s.cram, memory + MP_MEM_CRAM, sizeof(s.cram));
        memcpy(s.spr, memory + MP_MEM_SPRITES, sizeof(s.spr));
        s.scroll = scroll;
        s.bg1x = bg1x; s.bg1y = bg1y;
        s.bg2x = bg2x; s.bg2y = bg2y;
        s.bgctl = bgctl;
      });
      IntZ80(&cpu[0], INT_IRQ);
    }
  }

  // M6803: 894886 Hz / 60 = 14915 cycles; MSM5205 VCK -> NMI at 4 kHz (every 224 cycles)
  int snd_budget = 14915;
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
    if (snd_cpu.timer_counter < old_tc) { snd_cpu.tcsr |= 0x20; }
    if (old_tc <= snd_cpu.timer_output_compare &&
        snd_cpu.timer_counter >= snd_cpu.timer_output_compare) {
      snd_cpu.tcsr |= 0x40;
    }
  }
}

// MAME draw order: groups 0x3c, 0x7c, 0xbc, 0xfc, each from its top entry
// down to the group base; later sprites win.
void mpatrol::prepare_frame(void) {
  vblank.read(video);

  active_sprites = 0;
  for (int group = 0x3c; group <= 0xfc; group += 0x40) {
    for (int offs = group; offs >= (group & 0xc0); offs -= 4) {
      const uint8_t *s = video.spr + offs;
      int y = spriteLine(s[0]);
      int x = spriteColumn(s[3]);
      if (y <= -16 || y >= VIS_LINES || x <= -16 || x >= OUT_WIDTH) { continue; }
      sprite_S &spr = sprite[active_sprites++];
      spr.x = x;
      spr.y = y;
      spr.code = s[2] & 0x7f;
      spr.color = s[1] & 0x0f;  // gfx has 16 colors, MAME wraps
      spr.flags = ((s[1] & 0x40) ? FLIP_PIXELS : 0) | ((s[1] & 0x80) ? FLIP_ROWS : 0);
    }
  }
}

// Image rows 0..63 a bitmap (pen 0 transparent), wrapping at 256 px;
// 64..255 solid pen 3.
void mpatrol::draw_bg(const blit::Strip &s, int img, uint8_t bgx, uint8_t bgy) {
  const unsigned short *cmap = mpatrol_bg_cmap[img];
  for (int sr = 0; sr < blit::LINES; sr++) {
    if (bgImageY(s.top + sr, bgy) < BG_LINES) {
      continue;
    }
    unsigned short *dst = s.pixels + sr * OUT_WIDTH;
    for (int x = 0; x < OUT_WIDTH; x++) {
      dst[x] = cmap[BG_SOLID];
    }
  }

  const int x = (uint8_t)-bgImageX(0, bgx);  // image x 0
  const int y = bgy - CHAR_Y;                 // image row 0
  for (int half = 0; half < 2; half++) {
    const blit::Cells<uint16_t> bitmap = {bgs[2 * img + half], BG_HALF, BG_LINES};
    const int hx = x + half * BG_HALF;
    blit::draw(s, bitmap, hx, y, FLIP_NONE, cmap, blit::SKIP_PEN0);
    blit::draw(s, bitmap, hx - BG_WIDTH, y, FLIP_NONE, cmap, blit::SKIP_PEN0);
  }
}

// Tile row trow at output line y, scrolled from tilemap line 192 (charX).
void mpatrol::draw_chars(const blit::Strip &s, int trow, int y) {
  const uint16_t opaque = trow < OPAQUE_ROWS ? blit::ALL : blit::SKIP_PEN0;
  const uint8_t tx = charX(0, video.scroll, trow * 8);

  int col = tx >> 3;
  for (int x = -(tx & 7); x < OUT_WIDTH; x += 8, col = (col + 1) & (TILE_COLS - 1)) {
    const int idx = trow * TILE_COLS + col;
    const uint8_t attr = video.cram[idx];
    const blit::Cells<uint16_t> tile = {tiles[video.vram[idx] | ((attr & 0x80) << 1)], 8, 8};
    blit::draw(s, tile, x, y, FLIP_NONE, mpatrol_tx_cmap[attr & 0x7f], opaque);
  }
}

void mpatrol::draw_sprites(const blit::Strip &s) {
  for (int i = 0; i < active_sprites; i++) {
    const sprite_S &spr = sprite[i];
    const blit::Cells<uint16_t> cells = {sprites[spr.code], 16, 16};
    blit::draw(s, cells, spr.x, spr.y, spr.flags, mpatrol_spr_cmap[spr.color],
               (uint16_t)~mpatrol_spr_transp[spr.color]);
  }
}

// Strip y = output lines: black, bg images, the two tile rows the strip
// covers, sprites. Lines past VIS_LINES stay black.
void mpatrol::render_row(short row) {
  const int line = row * blit::LINES - FIRST_ROW;
  if (line < 0 || line >= VIS_LINES) {
    return;
  }

  const blit::Strip s = {frame_buffer, OUT_WIDTH, (int16_t)line};
  const unsigned short black = mpatrol_spr_cmap[0][0];
  for (int i = 0; i < OUT_WIDTH * blit::LINES; i++) {
    frame_buffer[i] = black;
  }

  const uint8_t ctl = video.bgctl;
  if (!(ctl & 0x20)) {
    if (!(ctl & 0x10)) { draw_bg(s, 0, video.bg2x, video.bg2y); }  // mountains
    // hills and city share the bg1 scroll registers, only one is drawn
    if (!(ctl & 0x02)) { draw_bg(s, 1, video.bg1x, video.bg1y); }
    else if (!(ctl & 0x04)) { draw_bg(s, 2, video.bg1x, video.bg1y); }
  }

  const int trow = charY(line) >> 3;
  const int y = trow * 8 - CHAR_Y;
  draw_chars(s, trow, y);
  draw_chars(s, (trow + 1) & (TILE_ROWS - 1), y + 8);
  draw_sprites(s);

  const int hidden = line + blit::LINES - VIS_LINES;
  if (hidden > 0) {
    memset(frame_buffer + (blit::LINES - hidden) * OUT_WIDTH, 0,
           hidden * OUT_WIDTH * sizeof(unsigned short));
  }
}

#ifdef LED_PIN
// logo colors: yellow title, green hills, orange ground
static constexpr CRGB MPATROL_LED_A(0xfdd801), MPATROL_LED_B(0x28a03c), MPATROL_LED_C(0xe6965a);

const CRGB mpatrol::MENU_LEDS[NUM_LEDS] = {
    MPATROL_LED_A, MPATROL_LED_B, MPATROL_LED_C, MPATROL_LED_C,
    MPATROL_LED_C, MPATROL_LED_B, MPATROL_LED_A};

// blink the first logo color while FIRE is held, else the menu colors
void mpatrol::gameLeds(CRGB *leds) {
  ledBlinkIf(leds, led_state, input->buttons_get() & BUTTON_FIRE, MPATROL_LED_A,
             MENU_LEDS);
}
#endif

#endif // GAME_MPATROL
