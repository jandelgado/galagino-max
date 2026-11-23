#include "../../catalog.h"
#ifdef GAME_MARIO

#include "mario.h"
#include "mario_rom_main.h"
#include "mario_tiles.h"
#include "mario_sprites.h"
#include "mario_palette.h"
#include "mario_rom_sound.h"
#include "mario_sample_walk0.h"
#include "mario_sample_walk1.h"
#include "mario_sample_skid.h"
#include "mario_logo.h"
#include "../../emulation/spriteflip.h"
#include "../../emulation/blit.h"
#include "../../emulation/audio_mix.h"

// Z80 opcode cycle table (static in Tables.h). A host test including
// Z80.c already has it in the same translation unit.
#ifndef MARIO_Z80_TABLES_INCLUDED
#include "../../cpus/z80/Tables.h"
#endif

mario::mario()
  : mario_rom_main(mario_rom_main_blob),
    mario_tiles(mario_tiles_blob),
    mario_sprites(mario_sprites_blob),
    mario_palette(mario_palette_blob),
    mario_rom_sound(mario_rom_sound_blob),
    mario_samples{ {mario_sample_walk0_blob}, {mario_sample_walk1_blob}, {mario_sample_skid_blob} } {
  rom = mario_rom_main.data();
  tiles = mario_tiles.data();
  sprite_gfx = mario_sprites.data();
  palette = mario_palette.data();
  sound_rom = mario_rom_sound.data();

  // triggered by the emulated CPU: unpack now, not mid-frame
  for (const auto &sample : mario_samples) {
    sample.data();
  }
}

const Logo &mario::logo(void) {
  return mario_logo;
}

void mario::reset() {
  machineBase::reset();
  cpu[0].ICount = 0;  // ResetZ80 loads the unset IPeriod
  latch = 0;
  scroll = 0;
  tune = 0;
  pan = 0;

  // MAME sound_reset: latches cleared, P1 0, P2 high impedance
  i8048_reset(&snd);
  snd.T0 = 0;
  snd.T1 = 0;
  p1 = 0;
  p2 = 0xff;
  dac = 0;
  skid = 0;
  sound_due = 0;
  sound_frac = 0;
}

// ROM (0x0000-0x5fff, 0xf000-0xffff) and RAM through the map; I/O is left
// for ioRead / ioWrite
void mario::start() {
  map.mapRead(0x0000, RAM_BASE - 1, rom);
  map.mapRead(ROM_HIGH, 0xffff, rom + ROM_HIGH_OFS);
  map.mapRead(RAM_BASE, RAM_END - 1, memory);
  map.mapWrite(RAM_BASE, RAM_END - 1, memory);
  selectCpu(0, map);
}

uint8_t mario::in0() {
  const unsigned int keys = input->buttons_get();
  uint8_t v = 0;

  if (keys & BUTTON_RIGHT) {
    v |= IN0_RIGHT;
  }
  if (keys & BUTTON_LEFT) {
    v |= IN0_LEFT;
  }
  if (keys & (BUTTON_FIRE | BUTTON_UP | BUTTON_A)) {
    v |= IN0_JUMP;
  }
  if (keys & BUTTON_START) {
    v |= IN0_START1;
  }
  return v;
}

unsigned char mario::ioRead(unsigned short Addr) {
  if (Addr == IN0_ADDR) {
    return in0();
  }
  if (Addr == IN1_ADDR) {
    return (input->buttons_get() & BUTTON_COIN) ? IN1_COIN1 : 0;
  }
  if (Addr == DSW_ADDR) {
    return MARIO_DIP;
  }
  return 0x00;
}

void mario::writeLatch(uint8_t bit, uint8_t value) {
  const uint8_t mask = 1 << bit;
  const uint8_t old = latch;
  latch = (value & 1) ? (latch | mask) : (latch & ~mask);

  // DMA rdy: the game programs the Z80 DMA every frame for 0x180 bytes
  // 6900 -> 7000 (measured in MAME), so the transfer is a fixed copy
  if (bit == LATCH_DMA && (latch & ~old & mask)) {
    memcpy(memory + SPRITE_RAM, memory + DMA_SRC, SPRITE_BYTES);
  }
  if (bit == LATCH_NMI && (latch & mask)) {
    game_started = 1;
  }
}

void mario::ioWrite(unsigned short Addr, unsigned char Value) {
  if (Addr == WALK_MARIO_ADDR || Addr == WALK_LUIGI_ADDR) {
    if (Value == WALK_START) {
      playSample(Addr == WALK_MARIO_ADDR ? 0 : 1);
    }
    return;
  }
  if ((Addr & ~7) == SOUND_ADDR) {
    writeSound(Addr & 7, Value);
    return;
  }
  if (Addr == SCROLL_ADDR) {
    scroll = Value;
    return;
  }
  if (Addr == TUNE_ADDR) {
    tune = Value;
    return;
  }
  if ((Addr & ~7) == LATCH_ADDR) {
    writeLatch(Addr & 7, Value);
  }
}

void mario::playSample(uint8_t i) {
  static const uint32_t counts[] = {
    mario_sample_walk0_samples, mario_sample_walk1_samples, mario_sample_skid_samples
  };
  voices[i].start(mario_samples[i].data(), counts[i]);
}

// 7f00-7f07: sound board inputs (MAME mario_sh3_w)
void mario::writeSound(uint8_t bit, uint8_t value) {
  const uint8_t on = value & 1;
  switch (bit) {
    case SOUND_IRQ:
      snd.notINT = !value;  // any nonzero value, MAME mario_sh3_w
      break;
    case SOUND_T0:
      snd.T0 = on;
      break;
    case SOUND_T1:
      snd.T1 = on;
      break;
    case SOUND_SKID:
      if (on && !skid) {
        playSample(2);
      }
      skid = on;
      break;
    default: {
      const uint8_t mask = 1 << (bit - SOUND_P1_BIT0);
      p1 = on ? (p1 | mask) : (p1 & ~mask);
      break;
    }
  }
}

void mario::wrI8048_port(struct i8048_state_S *state, unsigned char port, unsigned char pos) {
  if (port == 1) {
    p1 = pos;
  } else if (port == 2) {
    p2 = pos;
    // ROM in the whole 000-fff: fetch it directly, without the virtual
    // rdI8048_rom() per opcode byte (the 8035 never idles)
    snd.rom_direct = (p2 & P2_INTERNAL) ? nullptr : sound_rom;
    snd.rom_mask = 0xfff;
  }
}

unsigned char mario::rdI8048_port(struct i8048_state_S *state, unsigned char port) {
  if (port == 1) {
    return p1;
  }
  if (port == 2) {
    return p2 & ~P2_GROUNDED;
  }
  return 0;
}

unsigned char mario::rdI8048_xdm(struct i8048_state_S *state, unsigned char addr) {
  if (p2 & P2_TUNE) {
    return tune;
  }
  return sound_rom[((p2 & 7) << 8) | addr];
}

void mario::wrI8048_xdm(struct i8048_state_S *state, unsigned char addr, unsigned char data) {
  dac = data;
}

// 000-7ff: ROM, or with P2 bit 5 set MAME's bootstrap stub over the
// unused internal ROM (SEL MB1, JMP 000 -> 800); 800-fff: ROM
unsigned char mario::rdI8048_rom(struct i8048_state_S *state, unsigned short addr) {
  static const uint8_t STUB[] = { 0xf5, 0x04, 0x00 };
  addr &= 0xfff;
  if (addr < SOUND_BANK && (p2 & P2_INTERNAL)) {
    return addr < sizeof(STUB) ? STUB[addr] : 0x00;
  }
  return sound_rom[addr];
}

// 8035 until each of `samples` DAC samples is due, pushing them
void mario::runSound(uint16_t samples) {
  for (uint16_t n = 0; n < samples; n++) {
    sound_frac += SOUND_CYCLES_SAMPLE_Q16;
    sound_due += sound_frac >> 16;
    sound_frac &= 0xffff;
    while ((int32_t)(snd.cycles - sound_due) < 0) {
      i8048_step(&snd);
    }

    const uint16_t next = (dac_wr + 1) & (DAC_RING - 1);
    if (next != dac_rd) {
      dac_ring[dac_wr] = dac;
      dac_wr = next;
    }
  }
}

// Runs the main CPU for `cycles`. StepZ80 only counts prefixed opcodes,
// so the main opcode's cycles are charged here (Tables.h Cycles[]).
void mario::runZ80(int32_t cycles) {
  Z80 &z = cpu[0];
  z.ICount += cycles;
  while (z.ICount > 0) {
    // waiting for the NMI's frame flag: nothing happens until vblank,
    // and no Z80 side timer needs the cycles
    if (z.PC.W == IDLE_PC && !memory[IDLE_FLAG]) {
      z.ICount = 0;
      return;
    }

    z.ICount -= Cycles[opZ80(z.PC.W)];
    StepZ80(&z);
  }
}

void mario::run_frame(void) {
  selectCpu(0, map);
  for (uint8_t i = 0; i < SLICES; i++) {
    runZ80(Z80_CYCLES_FRAME / SLICES);
    runSound(SAMPLES_FRAME / SLICES);
  }

  vblank.publish([this](VideoState &v) {
    memcpy(v.tiles, memory + TILE_RAM, TILE_BYTES);
    memcpy(v.sprites, memory + SPRITE_RAM, SPRITE_BYTES);
    v.scroll = scroll;
    v.latch = latch;
    v.player1_x = memory[PLAYER1_X];
  });

  if (latch & (1 << LATCH_NMI)) {
    IntZ80(&cpu[0], INT_NMI);
  }
}

// native x of output column 0 where the output is one 240 px window
int mario::windowX() {
  if (OUT_WIDTH == mario_video::NATIVE_WIDTH) {
    return 0;
  }

#if defined(MARIO_CROP)
  return mario_video::CROP_LEFT;
#else
  return pan;
#endif
}

void mario::prepare_frame(void) {
  vblank.read(video);
  const bool flip = video.latch & (1 << LATCH_FLIP);
  const uint8_t pal = (video.latch & (1 << LATCH_PAL_BANK)) ? 16 : 0;

  // MAME draw_sprites: screen position from the 4 byte entry, the flip
  // latch mirrors position and image
  sprite_count = 0;
  for (uint8_t i = 0; i < SPRITES; i++) {
    const uint8_t *s = video.sprites + 4 * i;
    if (!s[0]) {
      continue;
    }

    Sprite &o = sprite_list[sprite_count++];
    int16_t y = 240 - ((s[0] + (flip ? 0xf8 : 0xfa)) & 0xff);
    int16_t x = s[3];
    uint8_t f = ((s[1] & 0x80) ? FLIP_PIXELS : 0) | ((s[1] & 0x40) ? FLIP_ROWS : 0);
    if (flip) {
      y = (y ^ 0xff) - 14;
      x = (x ^ 0xff) - 7;
      f ^= FLIP_PIXELS | FLIP_ROWS;
    } else {
      y += 1;
      x -= 8;
    }
    o.x = x;
    o.y = y;
    o.code = s[2];
    o.pen = ((s[1] & 0x0f) + pal) * 8;
    o.flip = f;
  }

#ifdef MARIO_SCROLL
  // Mario's sprite x on screen (flipped board: x ^ 0xff - 7)
  const uint8_t px = flip ? (uint8_t)((video.player1_x ^ 0xff) - 7) : (uint8_t)(video.player1_x - 8);
  pan = mario_video::pan_step(pan, mario_video::pan_target(px));
#endif
}

// Native lines [top, top + n) into strip s (s.top = top, native lines),
// native x - dx: tilemap opaque, then the sprites, later entries on top
void mario::drawLines(const blit::Strip &s, int dx, uint8_t n) {
  const bool flip = video.latch & (1 << LATCH_FLIP);
  const uint16_t bank = (video.latch & (1 << LATCH_GFX_BANK)) ? 256 : 0;
  const uint8_t pal = (video.latch & (1 << LATCH_PAL_BANK)) ? 16 : 0;

  // MAME: scrolly = data + 17; a flipped tilemap mirrors the scrolled
  // lines: tile rows from the bottom, each tile mirrored both ways, and
  // the scroll runs the other way (222 - data; the rest value 239 stays)
  const uint8_t scroll = flip ? (uint8_t)(222 - video.scroll) : video.scroll;
  const uint8_t v = (uint8_t)(s.top + scroll + 17);
  const uint8_t tflip = flip ? (FLIP_PIXELS | FLIP_ROWS) : FLIP_NONE;
  uint8_t first = v & 7;
  for (uint8_t line = 0, t = v >> 3; line < n; t = (t + 1) & 31) {
    const uint8_t count = 8 - first < n - line ? 8 - first : n - line;
    const uint8_t *row = video.tiles + 32 * (flip ? 31 - t : t);

    for (uint8_t c = 0; c < 32; c++) {
      const uint8_t code = row[c];
      const blit::Cells<uint16_t> tile = {tiles[code + bank], 8, 8};
      const int x = flip ? 248 - 8 * c : 8 * c;
      blit::rows(s, tile, x - dx, line, first, count, tflip, palette + (8 + (code >> 5) + pal) * 8,
                 blit::ALL);
    }
    line += count;
    first = 0;
  }

  for (uint8_t i = 0; i < sprite_count; i++) {
    const Sprite &o = sprite_list[i];
    const int top = o.y > s.top ? o.y : s.top;
    const int end = o.y + 16 < s.top + n ? o.y + 16 : s.top + n;
    if (top >= end) {
      continue;
    }

    const blit::Cells<uint32_t> cells = {sprite_gfx[o.code], 16, 16};
    blit::rows(s, cells, o.x - dx, top - s.top, top - o.y, end - top, o.flip, palette + o.pen,
               blit::SKIP_PEN0);
  }
}

// One strip of 8 native lines. 256 columns, crop, scroll: the output is a
// native x window; MARIO_SCALE drops columns: each line is drawn into a
// 256 px native line, then picked.
void mario::render_row(short row) {
  if (row < FIRST_ROW || row >= LAST_ROW) {
    return;
  }

  const int16_t line0 = VIS_TOP + 8 * (row - FIRST_ROW);
#ifdef MARIO_SCALE
  if (OUT_WIDTH != mario_video::NATIVE_WIDTH) {
    uint16_t native[mario_video::NATIVE_WIDTH];
    for (uint8_t l = 0; l < blit::LINES; l++) {
      drawLines(blit::Strip(native, mario_video::NATIVE_WIDTH, line0 + l), 0, 1);
      uint16_t *out = frame_buffer + l * OUT_WIDTH;
      for (uint16_t c = 0; c < OUT_WIDTH; c++) {
        out[c] = native[mario_video::scale_x(c)];
      }
    }
    return;
  }
#endif

  drawLines(blit::Strip(frame_buffer, OUT_WIDTH, line0), windowX(), blit::LINES);
}

// DAC ring (AC coupled like the board's output stage) plus the walk and
// skid voices, louder than the DAC as on the board (MAME netlist mix)
void mario::renderAudio(int16_t *out, int n) {
  for (int i = 0; i < n; i++) {
    if (dac_rd != dac_wr) {
      dac_last = dac_ring[dac_rd];
      dac_rd = (dac_rd + 1) & (DAC_RING - 1);
    }

    // one pole DC blocker, pole 255/256
    const int32_t in = (dac_last - 128) << 8;
    dc_out = in - dc_in + dc_out - (dc_out >> 8);
    dc_in = in;

    int32_t v = (dc_out >> 8) * 3 / 2;
    for (auto &voice : voices) {
      v += voice.next() * 4;
    }
    out[i] = audioClamp(v, AUDIO_MAX);
  }
}

#ifdef LED_PIN
// logo colors: red title, green and blue frame
static constexpr CRGB MARIO_LED_RED(0xe8070a), MARIO_LED_GREEN(0x0b930c), MARIO_LED_BLUE(0x0728df);

const CRGB mario::MENU_LEDS[NUM_LEDS] = {
    MARIO_LED_BLUE, MARIO_LED_GREEN, MARIO_LED_RED, MARIO_LED_RED,
    MARIO_LED_RED, MARIO_LED_GREEN, MARIO_LED_BLUE};

// POW hit bumps the screen (scroll y off its rest value): all LEDs red
void mario::gameLeds(CRGB *leds) {
  ledSolidIf(leds, video.scroll != SCROLL_REST, MARIO_LED_RED, MENU_LEDS);
}
#endif

#endif // GAME_MARIO
