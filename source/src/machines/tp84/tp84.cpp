#include "../../catalog.h"
#ifdef GAME_TP84

#include "tp84.h"
#include "../../emulation/z80_step.h"
#include "tp84_rom_main.h"
#include "tp84_rom_sub.h"
#include "tp84_rom_audio.h"
#include "tp84_tiles.h"
#include "tp84_sprites.h"
#include "tp84_palette.h"

// action key: START with a COIN pin or the galagino controller, else EXTRA
// (without a COIN pin BUTTON_START only follows a virtual coin, 600 ms late)
#ifdef INPUT_START_BUTTON
static const unsigned int ACTION_KEY = BUTTON_START;
#else
static const unsigned int ACTION_KEY = BUTTON_EXTRA;
#endif

tp84::tp84()
  : tp84_rom_main(tp84_rom_main_blob), tp84_rom_sub(tp84_rom_sub_blob),
    tp84_rom_audio(tp84_rom_audio_blob), tp84_tiles(tp84_tiles_blob),
    tp84_sprites(tp84_sprites_blob), tp84_rgb(tp84_rgb_blob), tp84_lut(tp84_lut_blob) {
  // m6809_reset() reads the reset vectors through these
  main_rom = tp84_rom_main.data();
  sub_rom = tp84_rom_sub.data();
  audio_rom = tp84_rom_audio.data();
  tiles = tp84_tiles.data();
  sprite_gfx = tp84_sprites.data();
  rgb = tp84_rgb.data();
  lut = tp84_lut.data();
  maps = Arena::create<CpuMaps>();
}

void tp84::reset() {
  machineBase::reset();               // clears memory[], mutes SN chips, resets Z80
  bands.reset();
  line = 0;
  main_irq_enable = sub_irq_mask = 0;
  palette_bank = scroll_x = scroll_y = 0;
  soundlatch = snd_irq_pend = 0;
  snd_cycles = 0;
  main_polls = sub_polls = snd_polls = 0;
  cmap_bank = -1;
  led_flash = 0;

  map_cpus();
  m6809_reset_map(&main_cpu, maps->main.pages());
  m6809_reset_map(&sub_cpu, maps->sub.pages());
}

// Read pages of plain RAM and ROM. Unmapped: main 0x5000-0x53ff (the task
// queue poll at 0x523A), sub 0x6400-0x67ff (sprite band RAM at 0x67A0)
void tp84::map_cpus() {
  MemMap &m = maps->main;
  m.mapRead(0x4000, 0x4fff, memory);
  m.mapRead(0x5400, 0x57ff, memory + TP84_SHARED + 0x400);
  m.mapRead(0x8000, 0xffff, main_rom);

  MemMap &s = maps->sub;
  s.mapRead(0x6000, 0x63ff, memory + TP84_SUB_RAM);
  s.mapRead(0x8000, 0x87ff, memory + TP84_SHARED);
  s.mapRead(0xe000, 0xffff, sub_rom);
}

// sound Z80: ROM and the 1 KB RAM with its mirrors to 0x5fff; latch,
// timer and sound chips stay with ioRead / ioWrite
void tp84::start() {
  reset();
  game_started = 1;

  map.mapRead(0x0000, 0x1fff, audio_rom);
  for (uint16_t a = 0x4000; a < 0x6000; a += Z80Map::PAGE_BYTES) {
    map.mapRead(a, a + Z80Map::PAGE_BYTES - 1, memory + TP84_SND_RAM);
    map.mapWrite(a, a + Z80Map::PAGE_BYTES - 1, memory + TP84_SND_RAM);
  }
  selectCpu(0, map);
}

// Instruction fetches outside the ROM windows (RAM code)
unsigned char GAME_IRAM tp84::m6809_read_opcode(m6809_state *s, uint16_t addr) {
  return m6809_read(s, addr);
}

unsigned char GAME_IRAM tp84::m6809_read(m6809_state *s, uint16_t addr) {
  if (s == &sub_cpu) {
    if (addr >= 0x67A0 && addr < 0x6800) return bands.ram[addr - 0x67A0];
    if ((addr & 0xF800) == 0x6000) return memory[TP84_SUB_RAM + (addr & 0x7FF)];
    if (addr == 0x2000) {                     // beam position
      sub_polls++;
      return line;
    }
    return 0xFF;
  }
  if ((addr & 0xF800) == 0x5000) {
    if (addr == 0x523A) {                     // task queue pointer, idle loop only
      main_polls++;
    }
    return memory[TP84_SHARED + (addr & 0x7FF)];
  }
  return main_read_io(addr);
}

uint8_t tp84::main_read_io(uint16_t addr) {
  const unsigned int keys = input->buttons_get();
  uint8_t v = 0xFF;
  switch (addr) {
    case 0x2800:                                         // SYSTEM
      if (keys & BUTTON_COIN)  v &= ~0x01;
      if (keys & BUTTON_START) v &= ~0x08;
      return v;
    case 0x2820:                                         // P1, 8-way
      if (keys & BUTTON_LEFT)  v &= ~0x01;
      if (keys & BUTTON_RIGHT) v &= ~0x02;
      if (keys & BUTTON_UP)    v &= ~0x04;
      if (keys & BUTTON_DOWN)  v &= ~0x08;
      if (keys & (BUTTON_FIRE | BUTTON_A | BUTTON_L1)) v &= ~0x10;   // shoot
      if (keys & (ACTION_KEY | BUTTON_B | BUTTON_R1)) v &= ~0x20;  // missile
      return v;
    case 0x2860: return TP84_DSW1;
    case 0x3000: {
      uint8_t d = TP84_DSW2;
      if (input->demoSoundsOff()) d |= TP84_DSW2_DEMO_SOUND_OFF;
      return d;
    }
  }
  return 0xFF;                                           // P2 0x2840, unmapped
}

void GAME_IRAM tp84::m6809_write(m6809_state *s, uint16_t addr, uint8_t val) {
  if (s == &sub_cpu) {
    sub_polls = 0;
    if ((addr & 0xF800) == 0x8000) {
      memory[TP84_SHARED + (addr & 0x7FF)] = val;
      // conservative wake: sub never writes 0x5740-0x577F/0x523A, frame IRQ is the real wake
      main_polls = 0;
      return;
    }
    if (addr >= 0x67A0 && addr < 0x6800) { bands.write(addr - 0x67A0, val, line); return; }
    if ((addr & 0xF800) == 0x6000) { memory[TP84_SUB_RAM + (addr & 0x7FF)] = val; return; }
    if (addr == 0x4000) {
      sub_irq_mask = val & 1;
      if (!sub_irq_mask) sub_cpu.irq_pending = 0;
    }
    return;                                              // 0x0000 watchdog
  }
  main_polls = 0;
  if (addr >= 0x4000 && addr < 0x5000) { memory[addr - 0x4000] = val; return; }
  if ((addr & 0xF800) == 0x5000) { memory[TP84_SHARED + (addr & 0x7FF)] = val; return; }
  switch (addr) {
    case 0x2800: palette_bank = val; return;
    case 0x3000:                                         // LS259 Q0: irq enable
      main_irq_enable = val & 1;
      if (!main_irq_enable) main_cpu.irq_pending = 0;
      return;
    case 0x3800: snd_irq_pend = 1; return;
    case 0x3A00:
      soundlatch = val;
      if (val == TP84_SND_PLAYER_DIE) led_flash = TP84_LED_FLASH_FRAMES;
      return;
    case 0x3C00: scroll_x = val; return;
    case 0x3E00: scroll_y = val; return;
  }
  // 0x2000 watchdog, 0x3001-0x3007 coin counters / flip (upright): ignored
}

// ---- Sound Z80 ----

// timer polls since the sound CPU's last write, RAM writes through the map included
uint8_t tp84::sndPolls() {
  if (takeMappedWrite()) {
    snd_polls = 0;
  }
  return snd_polls;
}

unsigned char HAL_HOT_CODE tp84::ioRead(unsigned short Addr) {
  if (Addr < 0x4000) return 0x00;                        // unpopulated ROM socket
  if ((Addr & 0xE000) == 0x6000) return soundlatch;
  if ((Addr & 0xE000) == 0x8000) {                      // (cycles / 1024) & 0x0F
    snd_polls = sndPolls() + 1;
    return snd_cycles >> 10;
  }
  return 0xFF;
}

void HAL_HOT_CODE tp84::ioWrite(unsigned short Addr, unsigned char Value) {
  snd_polls = 0;
  switch (Addr) {
    case 0xC001: sn[0].write(Value); return;
    case 0xC003: sn[1].write(Value); return;
    case 0xC004: sn[2].write(Value); return;
  }
  // 0xA000-0xA1FF RC filters, 0xC000 nop
}

// ---- Frame ----

// One frame = 256 beam lines from vblank (line 240) to the next vblank.
// Per line: both 6809s ~100 cycles, Z80 20 instructions. The sub CPU polls
// the beam (0x2000) to multiplex sprites, so the beam advances per line.
//
// Poll loop skip (~half of all CPU time). Both 6809 poll loops reload
// their state from RAM each pass, so polls with no write by that CPU in
// between repeat until something external changes; the CPU then stops,
// its remaining cycles are dropped:
// - main task loop: wakes on the frame IRQ. A sub write to shared RAM also
//   wakes it (conservative: the sub never writes 0x5740-0x577F/0x523A).
// - sub beam loop (empty sprite queues): wakes at line 0xE0, its exit.
// The Z80 timer only changes between lines, so a second timer poll in a
// line spins to the line end; whole timer loops are dropped, the loop
// phase is kept (bit-exact).
void HAL_HOT_CODE tp84::run_frame(void) {
  if (main_irq_enable) m6809_irq(&main_cpu);
  if (sub_irq_mask) m6809_irq(&sub_cpu);
  main_polls = sub_polls = 0;                            // let both CPUs take the IRQ
  bands.beginFrame();

  int main_debt = 0, sub_debt = 0;
  for (int n = 0; n < TP84_LINES; n++) {
    line = (uint8_t)(240 + n);                           // wraps 255 -> 0

    main_debt += TP84_CYCLES_LINE;
    while (main_debt > 0) {
      if (main_polls >= TP84_MAIN_SPIN) {
        main_debt = 0;
        break;
      }
      int c = m6809_step(&main_cpu, 4);
      main_debt -= (c > 0) ? c : 1;
    }
    sub_debt += TP84_CYCLES_LINE;
    while (sub_debt > 0) {
      if (sub_polls >= TP84_SUB_SPIN && line < TP84_SUB_SPIN_END) {
        sub_debt = 0;
        break;
      }
      int c = m6809_step(&sub_cpu, 4);
      sub_debt -= (c > 0) ? c : 1;
    }

    snd_polls = 0;
    for (int left = TP84_Z80_STEPS_LINE; left > 0; left--) {
      if (sndPolls() >= TP84_SND_SPIN) {
        left %= TP84_SND_LOOP;
        if (!left) {
          break;
        }
      }
      StepZ80(&cpu[0]);
    }
    snd_cycles = (snd_cycles + TP84_Z80_CYCLES_LINE) & 0x3FFF;
    if (snd_irq_pend && z80IrqReady(cpu[0])) {
      IntZ80(&cpu[0], INT_RST38);
      snd_irq_pend = 0;
    }
  }
  line = 240;

  publish_video();
}

// ---- Video ----

// Latch everything render reads at line 240, where MAME draws the frame
// when no sprite write forced a partial update.
void tp84::publish_video() {
  vblank.publish([this](VideoState &v) {
    static const uint8_t cols[4] = {0, 1, 30, 31};
    memcpy(v.bg_vram, &memory[TP84_BG_VRAM], 0x400);
    memcpy(v.bg_cram, &memory[TP84_BG_CRAM], 0x400);
    for (int ty = 0; ty < 32; ty++) {
      for (int i = 0; i < 4; i++) {
        v.hud_vram[ty][i] = memory[TP84_FG_VRAM + ty * 32 + cols[i]];
        v.hud_cram[ty][i] = memory[TP84_FG_CRAM + ty * 32 + cols[i]];
      }
    }
    v.scroll_x = scroll_x;
    v.scroll_y = scroll_y;
    v.palette_bank = palette_bank;
    v.n_sprites = bands.finish(v.sprites);
  });
}

// Char pen: rgb[0x80 | j<<4 | lut[(b & 0x18)<<3 | c<<2 | p]],
// sprite pen: rgb[j<<4 | lut[0x100 | c<<4 | p]], nibble 0 transparent.
void tp84::build_cmaps(uint8_t bank) {
  const uint8_t j = bank & 7;
  const uint16_t cbase = (bank & 0x18) << 3;
  for (int c = 0; c < 16; c++)
    for (int p = 0; p < 4; p++)
      cmap_tiles[c][p] = rgb[0x80 | (j << 4) | (lut[cbase | (c << 2) | p] & 0x0F)];
  for (int c = 0; c < 16; c++) {
    sprite_opaque[c] = 0;
    for (int p = 0; p < 16; p++) {
      const uint8_t n = lut[0x100 | (c << 4) | p] & 0x0F;
      cmap_sprites[c][p] = rgb[(j << 4) | n];
      if (n) sprite_opaque[c] |= 1 << p;
    }
  }
  cmap_bank = bank;
}

void tp84::prepare_frame(void) {
  vblank.read(video);
  if (video.palette_bank != cmap_bank) build_cmaps(video.palette_bank);
}

static constexpr int PANEL_W = 224;   // panel columns = native Y 239..16

// Tile column col of a tilemap at panel line y, opaque. idx = ty * stride
// + col: bg passes the full 32x32 map (stride 32), the HUD its 4 saved
// columns (stride 4). tm_y0 = tilemap y of panel column 0 (native Y 239);
// tile row ty shows at panel x tm_y0 - 8 * ty - 7, wrapping at 256.
void GAME_IRAM tp84::drawTiles(const blit::Strip &strip, const uint8_t *vram,
                               const uint8_t *cram, uint8_t stride, uint8_t col, int y,
                               uint8_t tm_y0) {
  uint8_t ty = tm_y0 >> 3;
  for (int x = (tm_y0 & 7) - 7; x < PANEL_W; x += 8, ty = (ty - 1) & 31) {
    const uint16_t idx = ty * stride + col;
    const uint8_t attr = cram[idx];
    const blit::Cells<uint16_t> tile = {tiles[((attr & 0x30) << 4) | vram[idx]], 8, 8};
    const uint8_t flip = ((attr & 0x40) ? FLIP_ROWS : 0) | ((attr & 0x80) ? FLIP_PIXELS : 0);
    blit::draw(strip, tile, x, y, flip, cmap_tiles[attr & 0x0F], blit::ALL);
  }
}

// Strip row 2..33 = native X 8*(row-2) .. +7; column c = native Y 239 - c.
void GAME_IRAM tp84::render_row(short row) {
  if (row < 2 || row >= 34 || !game_started) return;   // frame_buffer arrives cleared
  const blit::Strip strip = {frame_buffer, PANEL_W, 8 * row};

  // fg HUD, native X 0-15 / 240-255: not scrolled, opaque, covers sprites
  if (row < 4 || row >= 32) {
    const uint8_t tx = row - 2;                        // 0, 1, 30 or 31
    drawTiles(strip, &video.hud_vram[0][0], &video.hud_cram[0][0], 4, tx < 2 ? tx : tx - 28,
              strip.top, 239);
    return;
  }

  // bg column tm_x = native X + scroll: one or two tile columns
  const uint8_t tm_x = 8 * (row - 2) + video.scroll_x;
  const uint8_t tm_y0 = 239 + video.scroll_y;
  const int y = strip.top - (tm_x & 7);
  drawTiles(strip, video.bg_vram, video.bg_cram, 32, tm_x >> 3, y, tm_y0);
  if (tm_x & 7) {
    drawTiles(strip, video.bg_vram, video.bg_cram, 32, ((tm_x >> 3) + 1) & 31, y + 8, tm_y0);
  }

  for (uint8_t i = 0; i < video.n_sprites; i++) drawSprite(strip, video.sprites[i]);
}

// Native box X [x, x+16), Y [y, y+16), clipped to the slot's band
// [top, end) of native Y (panel columns) and visible Y 16..239. No wrap
// (MAME transmask clips).
void GAME_IRAM tp84::drawSprite(const blit::Strip &strip, const tp84_hw::Sprite &s) {
  const int ya = s.top > tp84_hw::VIS_TOP ? s.top : tp84_hw::VIS_TOP;
  const int yb = s.end < tp84_hw::VIS_END ? s.end : tp84_hw::VIS_END;
  blit::Strip band = strip;
  band.left = (int16_t)(tp84_hw::VIS_END - yb);
  band.right = (int16_t)(tp84_hw::VIS_END - ya);
  if (band.left >= band.right) return;

  const uint8_t color = s.attr & 0x0F;
  const blit::Cells<uint32_t> cells = {sprite_gfx[s.code], 16, 16};
  const uint8_t flip = ((s.attr & 0x40) ? 0 : FLIP_ROWS) | ((s.attr & 0x80) ? FLIP_PIXELS : 0);
  blit::draw(band, cells, s.sy - 16, s.x + 16, flip, cmap_sprites[color], sprite_opaque[color]);
}

#ifdef LED_PIN
// logo colors: navy with a silver center, red while the player dies
void tp84::gameLeds(CRGB *leds) {
  if (led_flash) {
    led_flash--;
    for (int i = 0; i < NUM_LEDS; i++) leds[i] = CRGB(0xaf0000);
    return;
  }
  for (int i = 0; i < NUM_LEDS; i++)
    leds[i] = (i == NUM_LEDS / 2) ? CRGB(0xbdbdbd) : CRGB(0x0e0050);
}

const CRGB tp84::MENU_LEDS[NUM_LEDS] = {CRGB(0xaf0000), CRGB(0xd2d200), CRGB(0xbdbdbd),
    CRGB(0xbdbdbd), CRGB(0xbdbdbd), CRGB(0xd2d200), CRGB(0xaf0000)};
#endif

#endif // GAME_TP84
