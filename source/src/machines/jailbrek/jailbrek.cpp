// ============================================================================
// machines/jailbrek/jailbrek.cpp
//
// Jail Break (Konami 1986, GX507), MAME konami/jailbrek.cpp + k005849.cpp.
// One Konami-1 6809 drives everything: 64x32 tilemap with row (or column)
// scroll, 48 sprites, the SN76489A and the VLM5030. Music tempo comes from
// 8 NMIs per frame, the game loop from the vblank IRQ.
// ============================================================================
#include "../../catalog.h"
#ifdef GAME_JAILBREK

#include "jailbrek.h"
#include "jailbrek_logo.h"
#include "../../emulation/input.h"
#include "jailbrek_rom.h"
#include "jailbrek_vlm.h"
#include "jailbrek_tilemap.h"
#include "jailbrek_spritemap.h"
#include "jailbrek_cmap.h"

#ifdef INPUT_START_BUTTON
static const unsigned int ACTION_KEY = BUTTON_START;
#else
static const unsigned int ACTION_KEY = BUTTON_EXTRA;
#endif

static const uint16_t ROM_BASE = 0x8000;
static const uint16_t VLM_ROM_SIZE = 0x2000;

// K005849 scanline timer: NMI on lines 16, 48, ... 240, vblank IRQ at 240
static const int NMI_LINE_MASK = 0x1f, NMI_LINE = 0x10;
static const int VBLANK_LINE = 240;

// VLM5030: 3.579545 MHz / 440 = 8136 Hz, 188.8 6809 cycles per sample
static const uint32_t VLM_HZ = 8136, AUDIO_HZ = 24000;
static const uint32_t CYCLES_PER_VLM_SAMPLE = 189;
// MAME routes SN and VLM at 1.0, as yiear
static const int32_t SPEECH_GAIN = 45, SPEECH_SHIFT = 12;

// K005849 control registers
static const uint8_t CTRL2_COLSCROLL = 0x04;
static const uint8_t CTRL3_SPR_BANK = 0x08;
static const uint8_t CTRL4_NMI = 0x01, CTRL4_IRQ = 0x02;  // b3 flip ignored (upright)
// VLM control 0x4000
static const uint8_t VLM_ST = 0x02, VLM_RST = 0x04;

// sprite_S::flags
static const uint8_t SPR_FLIP = FLIP_ROWS | FLIP_PIXELS;  // attr b5, b4
static const uint8_t SPR_HI = 0x04;                       // attr b6, code bit 8

// order: largest first, as the Arena plan packs them
jailbrek::jailbrek()
  : jailbrek_spritemap(jailbrek_spritemap_blob), jailbrek_rom(jailbrek_rom_blob),
    jailbrek_tilemap(jailbrek_tilemap_blob), jailbrek_vlm(jailbrek_vlm_blob) {
  sprites = jailbrek_spritemap.data();
  rom_ptr = jailbrek_rom.data();
  tiles = jailbrek_tilemap.data();
  vlm_rom = jailbrek_vlm.data();
  main_map = Arena::create<MemMap>();   // ARENA_EXTRA[0]
}

void jailbrek::reset() {
  machineBase::reset();
  memset(ctrl, 0, sizeof(ctrl));
  nmi_line = irq_line = false;

  main_cycles = 0;
  vlm.reset(vlm_rom, VLM_ROM_SIZE);
  vlm_next = 0;
  speech.reset(VLM_HZ, AUDIO_HZ);

  // RAM below the scroll / control page, and ROM
  main_map->mapRead(0x0000, JB_MEM_SCROLL - 1, memory);
  main_map->mapWrite(0x0000, JB_MEM_SCROLL - 1, memory);
  main_map->mapRead(ROM_BASE, 0xffff, rom_ptr);
  m6809_reset_map(&main_cpu, main_map->pages());
  main_cpu.konami1 = 1;
}

// ── 6809 ──

// Konami-1 decrypts every opcode fetch; the core does it for mapped pages
unsigned char jailbrek::m6809_read_opcode(m6809_state *s, uint16_t addr) {
  const uint8_t x = ((addr & 0x02) ? 0x80 : 0x20) | ((addr & 0x08) ? 0x08 : 0x02);
  return m6809_read(s, addr) ^ x;
}

// scroll RAM and I/O: the other RAM and ROM are in the map
unsigned char jailbrek::m6809_read(m6809_state *s, uint16_t addr) {
  if (addr < JB_MEM_END) {
    return memory[addr];
  }
  return read_io(addr);
}

uint8_t jailbrek::read_io(uint16_t addr) {
  switch (addr) {
    case 0x3100:
      return JAILBREK_DSW2 | (input->demoSoundsOff() ? JAILBREK_DSW2_DEMO_SOUND_OFF : 0);
    case 0x3200:
      return JAILBREK_DSW3;
    case 0x3300: {  // SYSTEM
      const unsigned int keys = input->buttons_get();
      uint8_t v = 0xff;
      if (keys & BUTTON_COIN) { v &= ~0x01; }
      if (keys & BUTTON_START) { v &= ~0x08; }
      return v;
    }
    case 0x3301: {  // P1: 8-way stick, BUTTON1 shoot, BUTTON2 weapon select
      const unsigned int keys = input->buttons_get();
      uint8_t v = 0xff;
      if (keys & BUTTON_LEFT) { v &= ~0x01; }
      if (keys & BUTTON_RIGHT) { v &= ~0x02; }
      if (keys & BUTTON_UP) { v &= ~0x04; }
      if (keys & BUTTON_DOWN) { v &= ~0x08; }
      if (keys & BUTTON_FIRE) { v &= ~0x10; }
      if (keys & (ACTION_KEY | BUTTON_B | BUTTON_L1 | BUTTON_R1)) { v &= ~0x20; }
      return v;
    }
    case 0x3303:
      return JAILBREK_DSW1;
    case 0x6000:
      vlm_catch_up();
      return vlm.bsy() ? 1 : 0;
    default:
      return 0xff;  // 3302 P2 (cocktail), unmapped
  }
}

void jailbrek::m6809_write(m6809_state *s, uint16_t addr, uint8_t val) {
  if (addr < JB_MEM_END) {
    memory[addr] = val;
    return;
  }
  if (addr >= 0x2040 && addr < 0x2048) {
    ctrl_w(addr & 7, val);
    return;
  }
  switch (addr) {
    case 0x3100: sn[0].write(val); return;
    case 0x4000:
      vlm_catch_up();
      vlm.st_w(val & VLM_ST);
      vlm.rst_w(val & VLM_RST);
      return;
    case 0x5000: vlm.data_w(val); return;
    default: return;  // ROM, 3000 coin counters, 3200, 3300 watchdog
  }
}

// ctrl4: clearing an enable bit releases its held line (MAME CLEAR_LINE)
void jailbrek::ctrl_w(uint8_t reg, uint8_t v) {
  ctrl[reg] = v;
  if (reg != 4) {
    return;
  }
  if (!(v & CTRL4_NMI)) { nmi_line = false; }
  if (!(v & CTRL4_IRQ)) {
    irq_line = false;
    main_cpu.irq_pending = 0;  // a masked request must not fire later
  }
  if (v & CTRL4_IRQ) { game_started = 1; }
}

// VLM samples up to the current 6809 cycle, so BSY polls see speech progress
void jailbrek::vlm_catch_up() {
  while ((int32_t)(main_cycles - vlm_next) >= 0) {
    speech.push(vlm.sample());
    vlm_next += CYCLES_PER_VLM_SAMPLE;
  }
}

// ── frame ──

// Main CPU idle loop (MAME dasm, same task queue code as yiear):
//   8073 LDX <$3C / LDD ,X / ASLA / BCS $8073
// waits for the task queue slot [<$3C] to lose bit 7, 44 % of the main
// CPU's instructions. The NMI and IRQ handlers fill the queue, so while PC
// is on the LDX, the slot is still empty and no IRQ can be taken, the rest
// of the line is spinning: charged in whole passes, cycle exact
// (main_cycles times the VLM).
static const uint16_t IDLE_PC = 0x8073, IDLE_END = 0x807A;  // LDX .. after BCS
static const uint8_t IDLE_PTR_DP = 0x3C;
static const uint8_t IDLE_SLOT_EMPTY = 0x80;
static const int IDLE_PASS_INSTR = 4;
static const int IDLE_PASS_CYCLES = 15;   // LDX 5 + LDD 5 + ASLA 2 + BCS 3

bool jailbrek::in_idle_loop() const {
  return main_cpu.PC > IDLE_PC && main_cpu.PC < IDLE_END;
}

bool jailbrek::main_idle() {
  if (main_cpu.PC != IDLE_PC) {
    return false;
  }
  // the core takes an IRQ only through m6809_irq(), called while irq_line
  if (irq_line && !(main_cpu.CC & M6809_CC_I)) {
    return false;
  }
  const uint16_t ptr = (main_cpu.DP << 8) | IDLE_PTR_DP;
  const uint16_t slot = (m6809_peek(&main_cpu, ptr) << 8) | m6809_peek(&main_cpu, ptr + 1);
  return m6809_peek(&main_cpu, slot) & IDLE_SLOT_EMPTY;
}

// One frame from line 0. NMI is edge triggered: asserting a held line
// again does nothing, the handler re-arms it by clearing ctrl4 b0.
// The IRQ line is level: re-requested while held, like MAME ASSERT_LINE.
void jailbrek::run_frame(void) {
  int debt = 0;
  for (int line = 0; line < LINES; line++) {
    if (line == VBLANK_LINE) {
      publish_video();
    }
    if ((line & NMI_LINE_MASK) == NMI_LINE && (ctrl[4] & CTRL4_NMI) && !nmi_line) {
      nmi_line = true;
      m6809_nmi(&main_cpu);
    }
    if (line == VBLANK_LINE && (ctrl[4] & CTRL4_IRQ)) {
      irq_line = true;
    }

    debt += CYCLES_PER_LINE;
    while (debt > 0) {
      if (main_idle()) {
        const int spun = (debt + IDLE_PASS_CYCLES - 1) / IDLE_PASS_CYCLES * IDLE_PASS_CYCLES;
        debt -= spun;
        main_cycles += spun;
        break;
      }
      if (irq_line) { m6809_irq(&main_cpu); }  // taken once CC.I clears
      // single steps inside the loop: a 4 step can't drift onto its LDX
      const int c = m6809_step(&main_cpu, in_idle_loop() ? 1 : 4);
      const int used = c > 0 ? c : 1;
      debt -= used;
      main_cycles += used;
    }
  }
  vlm_catch_up();
}

// Latch what render reads, where MAME raises vblank.
void jailbrek::publish_video() {
  vblank.publish([this](VideoState &s) {
    const int vis = FIRST_TILE_ROW * 64;
    memcpy(s.cram, memory + JB_MEM_CRAM + vis, sizeof(s.cram));
    memcpy(s.vram, memory + JB_MEM_VRAM + vis, sizeof(s.vram));
    memcpy(s.spr, memory + ((ctrl[3] & CTRL3_SPR_BANK) ? JB_MEM_SPR2 : JB_MEM_SPR),
           sizeof(s.spr));
    memcpy(s.scroll, memory + JB_MEM_SCROLL, sizeof(s.scroll));
    memcpy(s.ctrl, ctrl, sizeof(s.ctrl));
  });
}

// MAME order: offsets ascending, later sprites win.
void jailbrek::prepare_frame(void) {
  vblank.read(video);

  active_sprites = 0;
  for (int offs = 0; offs < SPRITE_BYTES; offs += 4) {
    const uint8_t *s = video.spr + offs;
    const uint8_t attr = s[1];
    const int x = s[2] - ((attr & 0x80) << 1) - 8;
    const int y = s[3] - 16;
    if (x <= -16 || x >= OUT_WIDTH || y <= -16 || y >= VIS_LINES) { continue; }
    sprite_S &spr = sprite[active_sprites++];
    spr.x = x;
    spr.y = y;
    spr.code = s[0];
    spr.color = attr & 0x0f;
    spr.flags = ((attr & 0x10) ? FLIP_PIXELS : 0) | ((attr & 0x20) ? FLIP_ROWS : 0) |
                ((attr & 0x40) ? SPR_HI : 0);
  }
}

// Opaque tile of native tile row nrow (0..31) at panel (x, y). Rows outside
// the snapshot are read live (column scroll only: credits, edge garbage).
void jailbrek::drawTile(const blit::Strip &strip, int nrow, int col, int x, int y) {
  const int vis = nrow - FIRST_TILE_ROW;
  uint8_t attr, code;
  if (vis >= 0 && vis < VIS_TILE_ROWS) {
    attr = video.cram[vis * 64 + col];
    code = video.vram[vis * 64 + col];
  } else {
    attr = memory[JB_MEM_CRAM + nrow * 64 + col];
    code = memory[JB_MEM_VRAM + nrow * 64 + col];
  }

  const blit::Cells<uint32_t> tile = {tiles[code | ((attr & 0xc0) << 2)], 8, 8};
  blit::draw(strip, tile, x, y, FLIP_NONE, jailbrek_tile_cmap[attr & 0x0f], blit::ALL);
}

// Row scroll: the strip's tile row scrolled by its 9 bit x value.
void jailbrek::drawTileRows(const blit::Strip &strip, int trow) {
  const int nrow = trow + FIRST_TILE_ROW;
  const uint16_t scroll = video.scroll[nrow] | ((video.scroll[nrow + 0x20] & 1) << 8);
  const uint16_t tx = (8 + scroll) & 511;

  int col = tx >> 3;
  for (int x = -(tx & 7); x < OUT_WIDTH; x += 8, col = (col + 1) & 63) {
    drawTile(strip, nrow, col, x, strip.top);
  }
}

// Column scroll: each 16 px group scrolled by its own y value, wraps at 256.
// The strip shows the lower part of one tile row and the upper part of the next.
void jailbrek::drawTileCols(const blit::Strip &strip, int trow) {
  for (int col = 1; col <= 30; col++) {  // native x 8..247
    const int g = col >> 1;
    const uint16_t scroll = video.scroll[g] | ((video.scroll[g + 0x20] & 1) << 8);
    const int ny = (8 * trow + 16 + scroll) & 255;
    const int x = (col - 1) * 8;
    const int y = strip.top - (ny & 7);

    drawTile(strip, ny >> 3, col, x, y);
    if (ny & 7) {
      drawTile(strip, ((ny >> 3) + 1) & 31, col, x, y + 8);
    }
  }
}

// Sprites that touch the strip, pens with lookup nibble 0 clear.
void jailbrek::drawSprites(const blit::Strip &strip) {
  const int top = strip.top - FIRST_ROW;  // visible line of strip line 0
  for (int i = 0; i < active_sprites; i++) {
    const sprite_S &s = sprite[i];
    if (s.y >= top + blit::LINES || s.y + 16 <= top) {
      continue;
    }

    const blit::Cells<uint32_t> cells = {sprites[s.code | ((s.flags & SPR_HI) << 6)], 16, 16};
    blit::draw(strip, cells, s.x, s.y + FIRST_ROW, s.flags & SPR_FLIP, jailbrek_spr_cmap[s.color],
               ~jailbrek_spr_transp[s.color]);
  }
}

// Opaque tiles, then sprites on top.
void jailbrek::render_row(short row) {
  const int trow = row - FIRST_ROW / 8;
  if (trow < 0 || trow >= VIS_TILE_ROWS) {
    return;
  }

  const blit::Strip strip = {frame_buffer, OUT_WIDTH, (int16_t)(8 * row)};
  if (video.ctrl[2] & CTRL2_COLSCROLL) {
    drawTileCols(strip, trow);
  } else {
    drawTileRows(strip, trow);
  }
  drawSprites(strip);
}

const Logo &jailbrek::logo(void) {
  return jailbrek_logo;
}

#ifdef LED_PIN
// from logos/jailbrek.png: red, orange, yellow
static constexpr CRGB JAILBREK_LED_RED = CRGB(0xe61e1e);
static constexpr CRGB JAILBREK_LED_ORANGE = CRGB(0xf18a0e);
static constexpr CRGB JAILBREK_LED_YELLOW = CRGB(0xfff078);

const CRGB jailbrek::MENU_LEDS[NUM_LEDS] = {
    JAILBREK_LED_RED, JAILBREK_LED_ORANGE, JAILBREK_LED_YELLOW, JAILBREK_LED_YELLOW,
    JAILBREK_LED_YELLOW, JAILBREK_LED_ORANGE, JAILBREK_LED_RED};

// blink red while FIRE is held, else the menu colors
void jailbrek::gameLeds(CRGB *leds) {
  ledBlinkIf(leds, led_state, input->buttons_get() & BUTTON_FIRE, JAILBREK_LED_RED, MENU_LEDS);
}
#endif

// ── audio, video core ──

void jailbrek::renderAudio(int16_t *out, int n) {
  Sn76489::renderBank(sn, out, n);
  int16_t voice[AUDIO_CHUNK];
  speech.render(voice, n);
  for (int i = 0; i < n; i++) {
    out[i] = audioClamp(out[i] + ((voice[i] * SPEECH_GAIN) >> SPEECH_SHIFT), AUDIO_MAX);
  }
}

#endif // GAME_JAILBREK
