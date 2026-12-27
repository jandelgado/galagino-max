// ============================================================================
// machines/trackfld/trackfld.cpp
//
// Track & Field (Konami 1983), MAME konami/trackfld.cpp, trackfld_a.cpp:
// memory maps, I/O and sprite RAM on trackfldBoard.
// ============================================================================
#include "../../catalog.h"
#ifdef GAME_TRACKFLD

#include "trackfld.h"
#include "../../emulation/input.h"
#include "trackfld_rom_main.h"
#include "trackfld_rom_sound.h"
#include "trackfld_vlm.h"
#include "trackfld_tilemap.h"
#include "trackfld_spritemap.h"
#include "trackfld_cmap.h"

static const uint16_t ROM_BASE = 0x6000;
static const uint16_t SOUND_ROM_SIZE = 0x2000;
static const uint32_t SOUND_RAM = 0x4000, SOUND_RAM_END = 0x6000;  // 1 KB, mirrored
static const uint8_t VLM_BSY = 0x10;  // 0xe002

static const int Z80_STEPS_PER_LINE = 20; // 3.58 MHz, tp84 / mikie calibration

static constexpr TrackfldBoardConfig BOARD = {
    264, 240, 97,         // 1.536 MHz / 60.6 / 264; 6.144 MHz pixel clock, 384 per line
    0x6160, 0x1a,         // LDX <$1a
    TF_MEM_VRAM, TF_MEM_CRAM,
    {0, 0x100, 0x200, 0}, // 768 tiles, MAME wraps larger codes
    0x0100, 0x0200,       // Z80 0xe003: A8 and A9
};

trackfld::trackfld()
  : trackfldBoard(BOARD),
    trackfld_rom_main(trackfld_rom_main_blob), trackfld_rom_sound(trackfld_rom_sound_blob),
    trackfld_vlm(trackfld_vlm_blob), trackfld_tilemap(trackfld_tilemap_blob),
    trackfld_spritemap(trackfld_spritemap_blob) {
  trackfld_rom_main.data();
  trackfld_rom_sound.data();
  attach({trackfld_vlm.data(), trackfld_tilemap.data(), trackfld_spritemap.data(),
          trackfld_tile_cmap, trackfld_spr_cmap, trackfld_spr_transp});
}

// RAM and ROM pages; opcodes from RAM go to m6809_read_opcode
void trackfld::map_main() {
  main_map->mapRead(0x1800, 0x1fff, memory + TF_MEM_RAM);
  main_map->mapWrite(0x1800, 0x1fff, memory + TF_MEM_RAM);
  main_map->mapRead(0x2800, 0x2fff, memory + TF_MEM_NVRAM);
  main_map->mapWrite(0x2800, 0x2fff, memory + TF_MEM_NVRAM);
  main_map->mapRead(0x3000, 0x3fff, memory + TF_MEM_VRAM);
  main_map->mapWrite(0x3000, 0x3fff, memory + TF_MEM_VRAM);
  main_map->unmapFetch(0x1800, 0x3fff);
  main_map->mapRead(ROM_BASE, 0xffff, trackfld_rom_main.data());
}

// ── main 6809 ──

// I/O only: RAM and ROM are in the map
unsigned char trackfld::m6809_read(m6809_state *s, uint16_t addr) {
  if ((addr & 0xff80) == 0x1200) {
    return TRACKFLD_DSW2 | (input->demoSoundsOff() ? TRACKFLD_DSW2_DEMO_SOUND_OFF : 0);
  }
  if ((addr & 0xff80) != 0x1280) {
    return 0xff;
  }

  const unsigned int keys = input->buttons_get();
  uint8_t v = 0xff;
  switch (addr & 3) {
    case 0:  // SYSTEM
      if (keys & BUTTON_COIN) { v &= ~0x01; }
      if (keys & BUTTON_START) { v &= ~0x08; }
      return v;
    case 1:  // IN0: run left B1 (b2), jump B2 (b1), run right B3 (b0)
      if (keys & (BUTTON_LEFT | BUTTON_A)) { v &= ~0x04; }
      if (keys & BUTTON_FIRE) { v &= ~0x02; }
      if (keys & (BUTTON_RIGHT | BUTTON_B)) { v &= ~0x01; }
      return v;
    case 2:  // IN1: players 3 and 4
      return v;
    default:
      return TRACKFLD_DSW1;
  }
}

void trackfld::m6809_write(m6809_state *s, uint16_t addr, uint8_t val) {
  if ((addr & 0xff80) == 0x1080) {
    latch_w(addr & 7, val & 1);
    return;
  }
  if ((addr & 0xff80) == 0x1100) {
    soundlatch = val;
  }
  // 0x1000 watchdog, ROM
}

// ── sound Z80 ──

// ROM and the 1 KB RAM, mirrored over 0x4000-0x5fff, through the map;
// I/O is left for ioRead / ioWrite
void trackfld::start() {
  map.mapRead(0x0000, SOUND_ROM_SIZE - 1, trackfld_rom_sound.data());
  for (uint32_t a = SOUND_RAM; a < SOUND_RAM_END; a += Z80Map::PAGE_BYTES) {
    map.mapRead(a, a + Z80Map::PAGE_BYTES - 1, memory + TF_MEM_SND);
    map.mapWrite(a, a + Z80Map::PAGE_BYTES - 1, memory + TF_MEM_SND);
  }
  selectCpu(0, map);
}

unsigned char trackfld::ioRead(unsigned short Addr) {
  switch (Addr & 0xe000) {
    case 0x6000:
      return soundlatch;
    case 0x8000:
      return sound_timer() & 0x0f;
    case 0xc000:
      sn[0].write(sn_latch);  // MAME: a read strobes the SN too
      return 0xff;
    case 0xe000:
      if ((Addr & 7) == 2) {
        return speech_busy() ? VLM_BSY : 0;
      }
      return 0xff;
    default:
      return 0;  // empty ROM 0x2000-0x3fff
  }
}

void trackfld::ioWrite(unsigned short Addr, unsigned char Value) {
  switch (Addr & 0xe000) {
    case 0xa000:
      sn_latch = Value;
      return;
    case 0xc000:
      sn[0].write(sn_latch);
      return;
    case 0xe000:
      break;
    default:
      return;
  }

  switch (Addr & 7) {
    case 0:
      dac = Value;
      return;
    case 3:
      vlm_pins(Addr);
      return;
    case 4:
      vlm.data_w(Value);
      return;
    default:
      return;  // e001 watchdog?
  }
}

void trackfld::run_sound_line() {
  for (int i = 0; i < Z80_STEPS_PER_LINE; i++) {
    take_sound_irq();
    StepZ80(&cpu[0]);
  }
}

// ── video ──

void trackfld::latch_rows(VideoState &s) {
  for (int r = 0; r < VIS_TILE_ROWS; r++) {
    const int row = r + FIRST_TILE_ROW;
    s.scroll[r] = memory[TF_MEM_SCRL + row] | ((memory[TF_MEM_SCRH + row] & 1) << 8);
  }
  memcpy(s.spr, memory + TF_MEM_SPR, SPRITE_BYTES);
  memcpy(s.spr + SPRITE_BYTES, memory + TF_MEM_SPR2, SPRITE_BYTES);
}

// MAME draws from the last sprite to the first (later entries on top)
void trackfld::add_sprites() {
  for (int offs = SPRITE_BYTES - 2; offs >= 0; offs -= 2) {
    const uint8_t *s = video.spr + offs;               // x, code
    const uint8_t *s2 = video.spr + SPRITE_BYTES + offs;  // attribute, y
    add_sprite(s[0] - 1, 240 - s2[1] + 1 - 16, s[1], s2[0]);
  }
}

#ifdef LED_PIN
// logo colors (quantized logos/trackfld.png): blue, yellow, white, red
static constexpr CRGB TRACKFLD_LED_BLUE(0x0000fb), TRACKFLD_LED_YELLOW(0xffff00),
                  TRACKFLD_LED_WHITE(0xfffffb), TRACKFLD_LED_RED(0xff0000);

const CRGB trackfld::MENU_LEDS[NUM_LEDS] = {
    TRACKFLD_LED_BLUE, TRACKFLD_LED_BLUE, TRACKFLD_LED_WHITE, TRACKFLD_LED_RED,
    TRACKFLD_LED_WHITE, TRACKFLD_LED_BLUE, TRACKFLD_LED_BLUE};

// yellow while the VLM5030 announcer speaks, else the menu colors
void trackfld::gameLeds(CRGB *leds) {
  ledSolidIf(leds, vlm.bsy(), TRACKFLD_LED_YELLOW, MENU_LEDS);
}
#endif

#endif // GAME_TRACKFLD
