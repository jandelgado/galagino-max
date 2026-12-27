#include "../../catalog.h"
#if defined(GAME_TRACKFLD) || defined(GAME_HYPERSPT)

#include "trackfld_board.h"
#include "../../emulation/z80_step.h"

// Both CPUs and the VLM share one timeline in 6809 cycles.

static const uint16_t VLM_ROM_SIZE = 0x2000;

// sound board timer: Z80 cycles / 1024, from the 6809 timeline
static const uint64_t Z80_HZ = 3579545, MAIN_HZ = 1536000;
static const uint32_t TIMER_DIV = 1024;

// DAC sampled at the audio rate: 400 samples per frame
static const uint16_t DAC_PER_FRAME = 400;

// VLM5030 3.579545 MHz / 440 = 8136 Hz: 188.8 6809 cycles per sample
static const uint32_t VLM_HZ = 8136, AUDIO_HZ = 24000;
static const uint32_t CYCLES_PER_VLM_SAMPLE = 189;

// MAME routes: SN 1.0, VLM 1.0, DAC 0.4. Full scale 1.0 = 4 SN channels at
// full volume (4 x 90 here): int16 x 360 / 32768 = 45 / 4096, DAC x 0.4
static const int32_t SPEECH_GAIN = 45, DAC_GAIN = 18, GAIN_SHIFT = 12;

// LS259: Q1 sound IRQ, Q7 vblank IRQ mask (Q0 flip, Q3/Q4 coin counters ignored)
static const uint8_t LATCH_SOUND_IRQ = 1, LATCH_IRQ_MASK = 7;

trackfldBoard::trackfldBoard(const TrackfldBoardConfig &config)
  : main_map(Arena::create<MemMap>()), cfg(config) {}

void trackfldBoard::reset() {
  machineBase::reset();
  irq_mask = irq_line = false;
  sound_q = snd_irq = false;
  soundlatch = sn_latch = 0;

  main_cycles = 0;
  dac = 0x80;
  dac_acc = 0;
  dac_ring.reset(AUDIO_HZ, AUDIO_HZ);
  vlm.reset(rom.vlm, VLM_ROM_SIZE);
  vlm_next = 0;
  speech.reset(VLM_HZ, AUDIO_HZ);

  map_main();
  m6809_reset_map(&main_cpu, main_map->pages());
  main_cpu.konami1 = 1;
}

// The core fetches and decrypts ROM opcodes from the map; opcodes from RAM
// come here undecrypted.
unsigned char trackfldBoard::m6809_read_opcode(m6809_state *s, uint16_t addr) {
  return m6809_read(s, addr);
}

void trackfldBoard::latch_w(uint8_t bit, bool q) {
  if (bit == LATCH_SOUND_IRQ) {
    if (q && !sound_q) { snd_irq = true; }
    sound_q = q;
    return;
  }
  if (bit != LATCH_IRQ_MASK) {
    return;
  }
  irq_mask = q;
  if (!irq_mask) { irq_line = false; }
  if (irq_mask) { game_started = 1; }
}

// ── sound board ──

bool trackfldBoard::take_sound_irq() {
  if (snd_irq && z80IrqReady(cpu[0])) {
    IntZ80(&cpu[0], INT_RST38);
    snd_irq = false;
  }
  return snd_irq;
}

uint32_t trackfldBoard::sound_timer() const {
  return (uint32_t)(main_cycles * Z80_HZ / MAIN_HZ / TIMER_DIV);
}

bool trackfldBoard::speech_busy() {
  vlm_catch_up();
  return vlm.bsy();
}

void trackfldBoard::vlm_pins(uint16_t addr) {
  vlm_catch_up();
  vlm.st_w(addr & cfg.vlm_st);
  vlm.rst_w(addr & cfg.vlm_rst);
}

// VLM samples up to the current cycle, so BSY polls see speech progress
void trackfldBoard::vlm_catch_up() {
  while ((int32_t)(main_cycles - vlm_next) >= 0) {
    speech.push(vlm.sample());
    vlm_next += CYCLES_PER_VLM_SAMPLE;
  }
}

void trackfldBoard::dac_tick() {
  dac_acc += DAC_PER_FRAME;
  while (dac_acc >= cfg.lines) {
    dac_acc -= cfg.lines;
    dac_ring.push((int16_t)((dac - 0x80) << 8));
  }
}

// ── frame ──

// Main CPU idle loop (decrypted opcodes), at cfg.idle_pc:
//   LDX <idle_ptr_dp / LDD ,X / ASLA / BCS to the LDX
// waits for the task queue slot to lose bit 7, 70-90% of the main CPU's
// cycles. Only the vblank IRQ handler fills the queue, so while PC is on the
// LDX, the slot is still empty and no IRQ can be taken, the rest of the line
// is spinning: charged in whole passes, cycle exact (main_cycles times the
// VLM and the timer).
static const uint8_t IDLE_SLOT_EMPTY = 0x80;
static const int IDLE_PASS_INSTR = 4;
static const int IDLE_PASS_CYCLES = 15;   // LDX 5 + LDD 5 + ASLA 2 + BCS 3
static const uint16_t IDLE_BYTES = 7;

bool trackfldBoard::in_idle_loop() const {
  return main_cpu.PC > cfg.idle_pc && main_cpu.PC < cfg.idle_pc + IDLE_BYTES;
}

bool trackfldBoard::main_idle() {
  if (main_cpu.PC != cfg.idle_pc) {
    return false;
  }
  // the core takes an IRQ only through m6809_irq(), called while irq_line
  if (irq_line && !(main_cpu.CC & M6809_CC_I)) {
    return false;
  }
  const uint16_t ptr = (main_cpu.DP << 8) | cfg.idle_ptr_dp;
  const uint16_t slot = (m6809_peek(&main_cpu, ptr) << 8) | m6809_peek(&main_cpu, ptr + 1);
  return m6809_peek(&main_cpu, slot) & IDLE_SLOT_EMPTY;
}

// Per line: 6809 by cycles, sound Z80, DAC samples. Vblank IRQ is a level:
// re-requested while held, like MAME ASSERT_LINE.
void trackfldBoard::run_frame(void) {
  int debt = 0;
  for (int line = 0; line < cfg.lines; line++) {
    if (line == cfg.vblank_line) {
      publish_video();
      if (irq_mask) { irq_line = true; }
    }

    debt += cfg.cycles_per_line;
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

    run_sound_line();
    dac_tick();
  }
  vlm_catch_up();
}

// ── video ──

// Latch what render reads, where MAME raises vblank.
void trackfldBoard::publish_video() {
  vblank.publish([this](VideoState &s) {
    const int vis = FIRST_TILE_ROW * 64;
    memcpy(s.vram, memory + cfg.vram_ofs + vis, sizeof(s.vram));
    memcpy(s.cram, memory + cfg.cram_ofs + vis, sizeof(s.cram));
    latch_rows(s);
  });
}

void trackfldBoard::prepare_frame(void) {
  vblank.read(video);
  active_sprites = 0;
  add_sprites();
}

// Native x, visible line y. Also drawn 256 px to the left for the wrap.
void trackfldBoard::add_sprite(int x, int y, uint16_t code, uint8_t attr) {
  if (y <= -16 || y >= VIS_LINES) {
    return;
  }
  for (int sx = x - CROP; sx > -16; sx -= NATIVE_WIDTH) {
    if (sx >= OUT_WIDTH) {
      continue;
    }
    sprite_S &spr = sprite[active_sprites++];
    spr.x = sx;
    spr.y = y;
    spr.code = code & 0xff;
    spr.color_block = code >> 8;
    spr.color = attr & 0x0f;
    spr.flags = ((attr & 0x40) ? 0 : FLIP_PIXELS) | ((attr & 0x80) ? FLIP_ROWS : 0);
  }
}

// One opaque tile row per strip, scrolled by its row scroll; 31 tiles cover
// the width when the row starts inside a tile.
void trackfldBoard::drawTiles(const blit::Strip &strip, int trow) {
  const uint8_t *vram = video.vram + trow * 64;
  const uint8_t *cram = video.cram + trow * 64;
  const uint16_t tx = (uint16_t)((CROP + video.scroll[trow]) & 511);

  int col = tx >> 3;
  for (int x = -(tx & 7); x < OUT_WIDTH; x += 8, col = (col + 1) & 63) {
    const uint8_t attr = cram[col];
    const uint16_t code = vram[col] + cfg.tile_bank[attr >> 6];
    const uint8_t flip = ((attr & 0x10) ? FLIP_PIXELS : 0) | ((attr & 0x20) ? FLIP_ROWS : 0);
    const blit::Cells<uint32_t> tile = {rom.tiles[code], 8, 8};
    blit::draw(strip, tile, x, strip.top, flip, rom.tile_cmap[attr & 0x0f], blit::ALL);
  }
}

// Sprites that touch the strip, pens with lookup 0 clear.
void trackfldBoard::drawSprites(const blit::Strip &strip) {
  const int top = strip.top - FIRST_ROW;  // visible line of strip line 0
  for (int i = 0; i < active_sprites; i++) {
    const sprite_S &s = sprite[i];
    if (s.y >= top + blit::LINES || s.y + 16 <= top) {
      continue;
    }

    const blit::Cells<uint32_t> cells = {rom.sprites[s.color_block << 8 | s.code], 16, 16};
    blit::draw(strip, cells, s.x, s.y + FIRST_ROW, s.flags, rom.spr_cmap[s.color],
               ~rom.spr_transp[s.color]);
  }
}

void trackfldBoard::render_row(short row) {
  const int trow = row - FIRST_ROW / 8;
  if (trow < 0 || trow >= VIS_LINES / 8) {
    return;
  }

  const blit::Strip strip = {frame_buffer, OUT_WIDTH, (int16_t)(8 * row)};
  drawTiles(strip, trow);
  drawSprites(strip);
}

// ── audio, video core ──

void trackfldBoard::renderAudio(int16_t *out, int n) {
  Sn76489::renderBank(sn, out, n);
  int16_t voice[AUDIO_CHUNK], dacs[AUDIO_CHUNK];
  speech.render(voice, n);
  dac_ring.render(dacs, n);
  for (int i = 0; i < n; i++) {
    const int32_t d = dac_dc.filter((dacs[i] * DAC_GAIN) >> GAIN_SHIFT);
    const int32_t v = (voice[i] * SPEECH_GAIN) >> GAIN_SHIFT;
    out[i] = audioClamp(out[i] + d + v, AUDIO_MAX);
  }
}

#endif // GAME_TRACKFLD || GAME_HYPERSPT
