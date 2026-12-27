// ============================================================================
// machines/hyperspt/hyperspt.cpp
//
// Hyper Sports (Konami 1984), MAME konami/hyperspt.cpp, trackfld_a.cpp:
// memory maps, I/O and sprite RAM on trackfldBoard.
// ============================================================================
#include "../../catalog.h"
#ifdef GAME_HYPERSPT

#include "hyperspt.h"
#include "../../emulation/input.h"
#include "../../emulation/z80_step.h"
#include "hyperspt_rom_main.h"
#include "hyperspt_rom_sound.h"
#include "hyperspt_vlm.h"
#include "hyperspt_tilemap.h"
#include "hyperspt_spritemap.h"
#include "hyperspt_cmap.h"

static const uint16_t ROM_BASE = 0x4000;
static const uint16_t SOUND_ROM_SIZE = 0x4000;
static const uint32_t SOUND_RAM = 0x4000, SOUND_RAM_END = 0x5000;

// 0x8000: sound timer bits 0-1, VLM5030 BSY
static const uint8_t TIMER_MASK = 0x03, VLM_BSY = 0x04;

static constexpr TrackfldBoardConfig BOARD = {
    256, 240, 100,        // 1.536 MHz / 60 / 256
    0x41b1, 0x1e,         // LDX <$1e
    HS_MEM_VRAM, HS_MEM_CRAM,
    {0, 0x200, 0x100, 0x300},  // attribute bit 7: code bit 8, bit 6: bit 9
    0x0010, 0x0020,       // Z80 0xc000: A4 and A5
};

// Z80 3.579545 MHz / 60, spread over the 256 lines in 1/256 cycles
static const int32_t SOUND_CYCLES_PER_FRAME = 59659, SOUND_DEBT_UNIT = 256;

hyperspt::hyperspt()
  : trackfldBoard(BOARD),
    hyperspt_rom_main(hyperspt_rom_main_blob), hyperspt_rom_sound(hyperspt_rom_sound_blob),
    hyperspt_vlm(hyperspt_vlm_blob), hyperspt_tilemap(hyperspt_tilemap_blob),
    hyperspt_spritemap(hyperspt_spritemap_blob) {
  hyperspt_rom_main.data();
  hyperspt_rom_sound.data();
  attach({hyperspt_vlm.data(), hyperspt_tilemap.data(), hyperspt_spritemap.data(),
          hyperspt_tile_cmap, hyperspt_spr_cmap, hyperspt_spr_transp});
}

void hyperspt::reset() {
  trackfldBoard::reset();
  sound_debt = 0;
}

// RAM and ROM pages; opcodes from RAM go to m6809_read_opcode
void hyperspt::map_main() {
  main_map->mapRead(HS_MEM_SPR, 0x13ff, memory + HS_MEM_SPR);
  main_map->mapWrite(HS_MEM_SPR, 0x13ff, memory + HS_MEM_SPR);
  main_map->mapRead(HS_MEM_VRAM, HS_MEM_END - 1, memory + HS_MEM_VRAM);
  main_map->mapWrite(HS_MEM_VRAM, HS_MEM_END - 1, memory + HS_MEM_VRAM);
  main_map->unmapFetch(HS_MEM_SPR, HS_MEM_END - 1);
  main_map->mapRead(ROM_BASE, 0xffff, hyperspt_rom_main.data());
}

// ── main 6809 ──

// I/O only: RAM and ROM are in the map
unsigned char hyperspt::m6809_read(m6809_state *s, uint16_t addr) {
  if (addr == 0x1600) {
    return HYPERSPT_DSW2 | (input->demoSoundsOff() ? HYPERSPT_DSW2_DEMO_SOUND_OFF : 0);
  }

  const unsigned int keys = input->buttons_get();
  uint8_t v = 0xff;
  switch (addr) {
    case 0x1680:  // SYSTEM
      if (keys & BUTTON_COIN) { v &= ~0x01; }
      if (keys & BUTTON_START) { v &= ~0x08; }
      return v;
    case 0x1681:  // P1: run left B1 (b2), action B2 (b1), run right B3 (b0)
      if (keys & (BUTTON_LEFT | BUTTON_A)) { v &= ~0x04; }
      if (keys & BUTTON_FIRE) { v &= ~0x02; }
      if (keys & (BUTTON_RIGHT | BUTTON_B)) { v &= ~0x01; }
      return v;
    case 0x1682:  // players 3 and 4
      return v;
    case 0x1683:
      return HYPERSPT_DSW1;
    default:
      return 0;
  }
}

void hyperspt::m6809_write(m6809_state *s, uint16_t addr, uint8_t val) {
  if ((addr & 0xfff8) == 0x1480) {
    latch_w(addr & 7, val & 1);
    return;
  }
  if (addr == 0x1500) {
    soundlatch = val;
  }
  // 0x1400 watchdog, ROM
}

// ── sound Z80 ──

// ROM and RAM through the map; I/O is left for ioRead / ioWrite
void hyperspt::start() {
  map.mapRead(0x0000, SOUND_ROM_SIZE - 1, hyperspt_rom_sound.data());
  map.mapRead(SOUND_RAM, SOUND_RAM_END - 1, memory + HS_MEM_SND);
  map.mapWrite(SOUND_RAM, SOUND_RAM_END - 1, memory + HS_MEM_SND);
  selectCpu(0, map);
}

unsigned char hyperspt::ioRead(unsigned short Addr) {
  switch (Addr) {
    case 0x6000:
      return soundlatch;
    case 0x8000:
      return (sound_timer() & TIMER_MASK) | (speech_busy() ? VLM_BSY : 0);
    default:
      return 0;
  }
}

void hyperspt::ioWrite(unsigned short Addr, unsigned char Value) {
  if ((Addr & 0xe000) == 0xc000) {
    vlm_pins(Addr);
    return;
  }
  switch (Addr) {
    case 0xa000:
      vlm.data_w(Value);
      return;
    case 0xe000:
      dac = Value;
      return;
    case 0xe001:
      sn_latch = Value;
      return;
    case 0xe002:
      sn[0].write(sn_latch);
      return;
    default:
      return;
  }
}

// Sound CPU idle loops, each
//   LD A,($8000) / AND 1 or 2 / JR Z or NZ to the LD
// waits for the timer bit. It holds still within a line, so whole passes
// that fit are skipped and the cut one is stepped: cycle exact.
static const int32_t IDLE_PASS_SOUND = 32;  // LD 13 + AND 7 + JR 12

bool hyperspt::sound_idle() const {
  switch (cpu[0].PC.W) {
    case 0x0240: return sound_timer() & 2;
    case 0x0247: return !(sound_timer() & 2);
    case 0x0317: return sound_timer() & 1;
    case 0x031e: return !(sound_timer() & 1);
    default: return false;
  }
}

void hyperspt::run_sound_line() {
  static const int32_t PASS = IDLE_PASS_SOUND * SOUND_DEBT_UNIT;

  sound_debt += SOUND_CYCLES_PER_FRAME;
  while (sound_debt > 0) {
    const bool irq_pending = take_sound_irq();
    if (sound_debt >= PASS && !irq_pending && sound_idle()) {
      z80EndShadow(cpu[0]);
      sound_debt %= PASS;
      continue;
    }
    sound_debt -= z80StepCycles(cpu[0]) * SOUND_DEBT_UNIT;
  }
}

// ── video ──

void hyperspt::latch_rows(VideoState &s) {
  for (int r = 0; r < VIS_TILE_ROWS; r++) {
    const uint8_t *scroll = memory + HS_MEM_SCROLL + 2 * (r + FIRST_TILE_ROW);
    s.scroll[r] = scroll[0] | ((scroll[1] & 1) << 8);
  }
  memcpy(s.spr, memory + HS_MEM_SPR, sizeof(s.spr));
}

// attribute, y, code, x; MAME draws from the last sprite to the first
void hyperspt::add_sprites() {
  for (int offs = SPRITE_RAM_BYTES - 4; offs >= 0; offs -= 4) {
    const uint8_t *s = video.spr + offs;
    add_sprite(s[3], 241 - s[1] - 16, s[2] | ((s[0] & 0x20) << 3), s[0]);
  }
}

#ifdef LED_PIN
// logo colors (quantized logos/hyperspt.png): gold, light blue, red
static constexpr CRGB HYPERSPT_LED_GOLD(0xb19128), HYPERSPT_LED_BLUE(0x41b2e7),
                  HYPERSPT_LED_RED(0xad0102);

const CRGB hyperspt::MENU_LEDS[NUM_LEDS] = {
    HYPERSPT_LED_RED, HYPERSPT_LED_BLUE, HYPERSPT_LED_BLUE, HYPERSPT_LED_GOLD,
    HYPERSPT_LED_BLUE, HYPERSPT_LED_BLUE, HYPERSPT_LED_RED};

// gold while the VLM5030 announcer speaks, else the menu colors
void hyperspt::gameLeds(CRGB *leds) {
  ledSolidIf(leds, vlm.bsy(), HYPERSPT_LED_GOLD, MENU_LEDS);
}
#endif

#endif // GAME_HYPERSPT
