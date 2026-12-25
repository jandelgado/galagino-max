#include "../../catalog.h"
#ifdef GAME_ROCNROPE

#include "rocnrope.h"
#include "rocnrope_main_rom.h"
#include "rocnrope_audio_rom.h"
#include "rocnrope_tilemap.h"
#include "rocnrope_spritemap.h"

// the time pilot board, 1 KB RAM mirrored over 0x3000-0x3fff
static const KonamiSound::Layout ROCNROPE_SOUND = {
  KonamiSound::BUS_MEMORY, 2, 0, {{0x00, 0x00}, {0x00, 0x00}},
  0x3000, 0x0400, 0x3fff, 0x8000, 0xffff, KonamiSound::IRQ_RISING,
  KonamiSound::TIMER_TIMEPLT, 1789772, 7
};

// Wait loops of the sound program for the next timer tick: port B is read
// by rst 08 (ld (5000),a; ld a,(4000); ret):
//   00c3: ld a,0f; rst 08; and 80; jr nz,00c3
//   00ca: ld a,0f; rst 08; and 80; jr z,00ca
// A pass takes 73 cycles, the read comes 31 cycles in.
static const KonamiSound::IdleLoops ROCNROPE_IDLE = {
  {0x00c3, 73, 31, 0x80, KonamiSound::STAY_SET, 0},
  {0x00ca, 73, 31, 0x80, KonamiSound::STAY_CLEAR, 0},
};

static const uint16_t SOUND_ROM_SIZE = 0x2000;

rocnrope::rocnrope()
  : rocnrope_audio_rom(rocnrope_audio_rom_blob),
    rocnrope_main_rom(rocnrope_main_rom_blob),
    rocnrope_spritemap(rocnrope_spritemap_blob),
    rocnrope_tilemap(rocnrope_tilemap_blob),
    work_ram(Arena::alloc<uint8_t>(WORK_RAM_BYTES)),
    snd_ram(Arena::alloc<uint8_t>(SND_RAM_BYTES)),
    map(*Arena::create<Z80Map>()),
    main_map(*Arena::create<MemMap>()),
    sound(ROCNROPE_SOUND, ROCNROPE_IDLE) {
	// In ctor: m6809_reset() reads the reset vector through these.
	main_rom_ptr = rocnrope_main_rom.data();
	audio_rom_ptr = rocnrope_audio_rom.data();
}

void rocnrope::reset() {
  machineBase::reset();
  memset(work_ram, 0, WORK_RAM_BYTES);
  memset(snd_ram,  0, SND_RAM_BYTES);
  irq_mask     = 0;
  sound.reset();
  map_main();
  m6809_reset_map(&main_cpu, main_map.pages());
  // S=0 after reset causes early JSR to push to ROM space (write ignored),
  // then RTS reads reset vector → infinite restart. Set S to top of work RAM.
  main_cpu.S = 0x5FFF;
  main_cpu.konami1 = 1;
}

// RAM and ROM pages; the core decrypts the ROM opcodes. Opcodes from RAM go
// to m6809_read_opcode undecrypted, as before the map. Data reads of the
// input page 0x3000 and of the last ROM page (vectors from RAM) stay with
// m6809_read.
void rocnrope::map_main() {
  main_map.mapRead(0x0000, 0x1fff, work_ram);
  main_map.mapRead(0x2000, 0x2fff, work_ram);
  main_map.mapRead(0x3400, 0x3fff, work_ram + 0x1400);
  main_map.mapRead(0x4000, 0x5fff, memory);
  main_map.unmapFetch(0x0000, 0x5fff);
  main_map.mapWrite(0x0000, 0x1fff, work_ram);
  main_map.mapWrite(0x2000, 0x3fff, work_ram);
  main_map.mapWrite(0x4000, 0x5fff, memory);
  main_map.mapRead(0x6000, 0xfbff, main_rom_ptr);
  main_map.mapFetch(0xfc00, 0xffff, main_rom_ptr + 0x9c00);
}

// sound Z80: ROM and RAM through the map; the AY chips stay with ioRead /
// ioWrite
void rocnrope::start() {
  reset();
  game_started = 1;

  sound.attach(audio_rom_ptr, SOUND_ROM_SIZE, snd_ram);
  sound.mapMemory(map);
  selectCpu(0, map);
}

// ============================================================
// KONAMI-1 main CPU: opcode read (address-dependent XOR decryption)
//
// The KONAMI-1 custom CPU decrypts ONLY opcode fetches (not operands),
// with an XOR mask selected by address bits 1 and 3 (addr & 0x0A):
//   (a & 0x0A) == 0x0 -> ^0x22   (a & 0x0A) == 0x2 -> ^0x82
//   (a & 0x0A) == 0x8 -> ^0x28   (a & 0x0A) == 0xA -> ^0x88
// Equivalently: mask = (a&0x02 ? 0x80:0x20) | (a&0x08 ? 0x08:0x02).
// Only bytes at/above the encryption boundary (ROM at 0x6000) are decrypted.
// Operand bytes are fetched via m6809_read() and stay unencrypted.
// ============================================================
unsigned char rocnrope::m6809_read_opcode(m6809_state *s, uint16_t addr) {
  if (addr >= 0xFFF2 && addr <= 0xFFFD)
    return memory[RNR_VECTORS + (addr - 0xFFF2)];
  if (addr >= 0x6000) {
    uint8_t xormask = ((addr & 0x02) ? 0x80 : 0x20) | ((addr & 0x08) ? 0x08 : 0x02);
    return main_rom_ptr[addr - 0x6000] ^ xormask;
  }
  if (addr >= 0x4000)
    return memory[addr - 0x4000];  // sprite/video RAM (CPU 0x4000-0x5FFF)
  return work_ram[addr & 0x1FFF];  // work RAM (CPU 0x0000-0x3FFF, 8KB mirrored)
}

// ============================================================
// KONAMI-1 main CPU: data read (no decryption)
// ============================================================
unsigned char rocnrope::m6809_read(m6809_state *s, uint16_t addr) {
  if (addr >= 0xFFF2 && addr <= 0xFFFD)
    return memory[RNR_VECTORS + (addr - 0xFFF2)];
  if (addr >= 0x6000)
    return main_rom_ptr[addr - 0x6000];   // last page only, the rest is mapped

  // Input ports
  if (addr == 0x3000) {
    uint8_t dsw2 = ROCNROPE_DSW2;
    if (input->demoSoundsOff()) dsw2 |= ROCNROPE_DSW2_DEMO_SOUND_OFF;
    else                        dsw2 &= ~ROCNROPE_DSW2_DEMO_SOUND_OFF;
    return dsw2;
  }
  if (addr == 0x3080) {
    uint8_t keys = input->buttons_get();
    uint8_t val  = 0xFF;
    // The coin key doubles as button 2 (enemy flash) during play: only insert
    // credits outside the game. Game state var (CPU 0x5002, IRQ dispatch):
    // 0=boot, 1=attract, 2=credited/press start, 3=gameplay, 4=game over.
    if ((keys & BUTTON_COIN) && memory[0x1002] <= 2) val &= ~0x01;
    if (keys & BUTTON_START) val &= ~0x08;
    return val;
  }
  if (addr == 0x3081) {
    unsigned int keys = input->buttons_get();
    uint8_t val  = 0xFF;
    if (keys & BUTTON_LEFT)  val &= ~0x01;
    if (keys & BUTTON_RIGHT) val &= ~0x02;
    if (keys & BUTTON_UP)    val &= ~0x04;
    if (keys & BUTTON_DOWN)  val &= ~0x08;
    if (keys & BUTTON_FIRE)  val &= ~0x10;
    if (keys & (BUTTON_COIN | BUTTON_B)) val &= ~0x20;  // button 2 (flash): B, or the coin key
    return val;
  }
  if (addr == 0x3082) return 0xFF;  // P2 idle
  if (addr == 0x3083) return ROCNROPE_DSW1;
  if (addr == 0x3100) return ROCNROPE_DSW3;

  if (addr >= 0x4000)
    return memory[addr - 0x4000];  // sprite/video RAM (CPU 0x4000-0x5FFF)
  return work_ram[addr & 0x1FFF];  // work RAM (CPU 0x0000-0x3FFF, 8KB mirrored)
}

// ============================================================
// KONAMI-1 main CPU: data write
// ============================================================
void rocnrope::m6809_write(m6809_state *s, uint16_t addr, uint8_t val) {
  if (addr < 0x4000) {
    work_ram[addr & 0x1FFF] = val;
    return;
  }
  if (addr < 0x6000) {
    memory[addr - 0x4000] = val;    // sprite/video RAM (CPU 0x4000-0x5FFF)
    return;
  }

  // Watchdog at 0x8000 (ignore)
  if (addr == 0x8000) return;

  // LS259 latch: 0x8080-0x8087 (addr bits 2:0 = Q output, data bit0 = value)
  if (addr >= 0x8080 && addr <= 0x8087) {
    uint8_t bit  = addr & 0x07;
    uint8_t bval = val & 1;
    switch (bit) {
      case 0: break;  // Q0 = flip screen (ignored)
      case 1:         // Q1 = sound CPU IRQ trigger (edge-triggered)
        sound.irq(bval);
        break;
      case 2: break;  // Q2 = mute (ignored)
      case 3: break;  // Q3 = coin counter 0
      case 4: break;  // Q4 = coin counter 1
      case 7:
        irq_mask = bval;
        if (!bval) main_cpu.irq_pending = 0;  // CLEAR_LINE when disabling
        break;  // Q7 = IRQ enable
    }
    return;
  }

  // Sound data latch: 0x8100
  if (addr == 0x8100) {
    sound.latch(val);
    return;
  }

  // Interrupt vector write: 0x8182-0x818D → stores to RAM[RNR_VECTORS+offset]
  // CPU reads vectors from 0xFFF2-0xFFFD (same offset: addr-0x8182 = vect idx)
  if (addr >= 0x8182 && addr <= 0x818D) {
    memory[RNR_VECTORS + (addr - 0x8182)] = val;
    return;
  }
}

// ============================================================
// Z80 sound CPU (timeplt_audio, same as Tutankham/TimePlt)
// ============================================================
unsigned char rocnrope::ioRead(unsigned short Addr) {
  return sound.rd(Addr);
}

void rocnrope::ioWrite(unsigned short Addr, unsigned char Value) {
  sound.wr(Addr, Value);
}

// ============================================================
// Frame execution: M6809 @ 1.536 MHz + Z80 @ 1.789 MHz
// ============================================================
void rocnrope::run_frame(void) {
  static const int PASSES = INST_PER_FRAME / 2;
  sound.beginFrame(PASSES);
  for (int i = 0; i < PASSES; i++) {
    // 9 instructions x 625 = 5625/frame ~ 25.3k cycles at ~4.5 CPI, matching
    // the real 1.536 MHz 6809 (25600 cycles/frame). 8 was ~12% too slow.
    m6809_step(&main_cpu, 9);

    sound.run(cpu[0]);
  }
  sound.endFrame();

  // VBlank IRQ to main CPU (every frame when irq_mask=1)
  if (irq_mask)
    m6809_irq(&main_cpu);
}

// ============================================================
// Sprite extraction (before rendering)
// Sprite RAM layout (MAME rocnrope draw_sprites):
//   spriteram[0] at CPU 0x4400 = MEM[RNR_SPRITE0]: y_pos + code
//   spriteram[1] at CPU 0x4000 = MEM[RNR_SPRITE1]: attr + x_pos
//
//   offs step -2, from 0x2E down to 0x00 (24 sprites):
//     y_raw   = spriteram[0][offs]     → X on MAME portrait screen: 240 - y_raw
//     code    = spriteram[0][offs+1]
//     attr    = spriteram[1][offs]     → color[3:0], flipX[6], flipY[7] inverted
//     x_raw   = spriteram[1][offs+1]  → Y on MAME portrait screen
//
// Coordinate mapping: Roc'n Rope is ROT270 in MAME, i.e. the OPPOSITE
// rotation of Time Pilot (ROT90). Relative to the TimePlt recipe the
// final portrait image is rotated 180°: both screen axes reversed.
//   MAME native dest: destx = 240 - y_raw, desty = x_raw
//   TimePlt (ROT90):  x_port = 224 - desty, y_port = destx + 16
//   ROT270 = +180°:   x_port = desty - 16  → spr.x = x_raw - 16
//                     y_port = 256 - destx → spr.y = y_raw + 16
// Both flip flags are inverted vs the ROT90 recipe (180° pixel flip).
// ============================================================
void rocnrope::prepare_frame(void) {
  active_sprites = 0;
  if (!game_started) return;

  for (int offs = 0x2E; offs >= 0 && active_sprites < 128; offs -= 2) {
    uint8_t y_raw = memory[RNR_SPRITE0 + offs];
    uint8_t code  = memory[RNR_SPRITE0 + offs + 1];
    uint8_t attr  = memory[RNR_SPRITE1 + offs];
    uint8_t x_raw = memory[RNR_SPRITE1 + offs + 1];

    uint8_t color  = attr & 0x0F;
    uint8_t flip_x = (attr >> 6) & 1;
    uint8_t flip_y = (~attr >> 7) & 1;  // bit7=0 means flipY (inverted)

    // Skip offscreen sprites
    int mame_x = 240 - y_raw;
    if (mame_x <= -16 || mame_x >= 256) continue;

    struct sprite_S spr;
    spr.x     = (int)x_raw - 16;
    spr.y     = (int)y_raw + 16;
    spr.code  = code;
    spr.color = color;
    // 180° vs ROT90 recipe: both flip senses inverted
    spr.flags = (flip_y ? 0 : FLIP_PIXELS) | (flip_x ? 0 : FLIP_ROWS);

    if (spr.y > -16 && spr.y < 304 && spr.x > -16 && spr.x < 224)
      sprite[active_sprites++] = spr;
  }
}

// ============================================================
// Tile: 4bpp, code = videoRAM + bit7 of colorRAM (512), color = colorRAM
// bits 3:0, flip bit6 / bit5 of colorRAM. Cells in ROT270 orientation.
// ============================================================
void rocnrope::drawTile(const blit::Strip &strip, char col) {
  // ROT270 scan_rows mapping (NOT the Pacman/TimePlt tileaddr[][] table,
  // which encodes the opposite ROT90 rotation): native tile row my = col+2
  // (portrait col → native row, forward), native tile col mx = 33-row
  // (portrait row → native col, reversed). addr = my*32 + mx.
  const unsigned short ta = 32 * (col + 2) + (33 - (strip.top >> 3));
  const uint8_t attr = memory[RNR_COLORRAM + ta];
  const unsigned short code = memory[RNR_VIDEORAM + ta] + ((attr & 0x80) ? 256 : 0);

  // 90° rotation swaps the flip axes: MAME native FLIPX (bit6) mirrors the
  // panel rows, native FLIPY (bit5) the pixels of a row.
  const uint8_t flip = ((attr & 0x40) ? FLIP_ROWS : 0) | ((attr & 0x20) ? FLIP_PIXELS : 0);
  const blit::Cells<uint32_t> tile = {rocnrope_tilemap[code], 8, 8};
  blit::draw(strip, tile, 8 * col, strip.top, flip, rocnrope_tile_cmap[attr & 0x0F], blit::ALL);
}

// Sprite: pen 0 transparent
void rocnrope::drawSprite(const blit::Strip &strip, const sprite_S &s) {
  const blit::Cells<uint32_t> cells = {rocnrope_spritemap[s.code], 16, 16};
  blit::draw(strip, cells, s.x, s.y, s.flags, rocnrope_sprite_cmap[s.color], blit::SKIP_PEN0);
}

// ============================================================
// Render row: tiles then sprites (no layering needed for this game)
// ============================================================
void rocnrope::render_row(short row) {
  if (row < 2 || row >= 34) return;
  if (!game_started) return;

  const blit::Strip strip = {frame_buffer, 224, 8 * row};
  for (char col = 0; col < 28; col++)
    drawTile(strip, col);

  for (unsigned char s = 0; s < active_sprites; s++) {
    if (sprite[s].y < 8 * (row + 1) && (sprite[s].y + 16) > 8 * row)
      drawSprite(strip, sprite[s]);
  }
}

const Logo &rocnrope::logo(void) {
  return rocnrope_logo;
}

#ifdef LED_PIN
void rocnrope::gameLeds(CRGB *leds) {
  static constexpr LedDotFx DOT = {33, LedPath::BOUNCE, LED_YELLOW, LED_BLACK,
                                   {CRGB(0, 80, 0), CRGB(0, 80, 0), CRGB(0, 80, 0), CRGB(0, 80, 0),
                                    CRGB(0, 80, 0), CRGB(0, 80, 0), CRGB(0, 80, 0)}};
  ledDot(leds, led_state, DOT);
}

const CRGB rocnrope::MENU_LEDS[NUM_LEDS] = {LED_YELLOW, LED_GREEN, LED_RED, LED_WHITE, LED_RED, LED_GREEN, LED_YELLOW};
#endif

#endif // GAME_ROCNROPE
