#include "../../catalog.h"
#ifdef GAME_POLEPOS

#include "polepos.h"
#include "polepos_dipswitches.h"
#include "polepos_rom_z80.h"
#include "polepos_rom_sub1.h"
#include "polepos_rom_sub2.h"
#include "polepos_gfx.h"
#include "polepos_road.h"
#include "polepos_colors.h"
#include "polepos_sound_roms.h"
#include "polepos_wavetable.h"
#include "../../emulation/audio_mix.h"
#include "../../emulation/z80_step.h"

// frame (MAME screen 264 lines, QUALIFIER pp_run_frame)
static const uint16_t LINES = 264;
static const int32_t LINE_CYCLES = 192;
static const uint16_t SLICE_LINES = 4;   // IRQ and NVI lines are multiples of 4
static const int32_t SLICE_CYCLES = LINE_CYCLES * SLICE_LINES;
static const uint16_t IRQ_LINE_A = 64, IRQ_LINE_B = 192, NVI_LINE = 240, LINE_128V = 128;
static const int32_t IRQ_ACK_CYCLES = 13;   // IM 1

// LS259 latch bits
static const uint8_t LATCH_IRQON = 0, LATCH_IOSEL = 1, LATCH_CLSON = 2, LATCH_GASEL = 3, LATCH_RESB = 4,
                     LATCH_RESA = 5, LATCH_SB0 = 6, LATCH_CHACL = 7;

// Z80 map
static const uint16_t Z80_ROM_END = 0x3000;
static const uint16_t SHARED_Z80 = 0x4000, SHARED_Z80_END = 0x5800;
static const uint16_t N06_DATA = 0x9000, N06_END = 0xa000, N06_CTRL = 0x0100;
static const uint16_t IO_FIRST = 0xa000, IO_END = 0xb000;
static const uint8_t IO_READY = 0, IO_WATCHDOG = 1, IO_ENGINE_LSB = 2, IO_ENGINE_MSB = 3;
static const uint8_t READY_128V = 0x02, READY_ADC = 0x08;
static const uint8_t ADC_PORT = 0x00;
static const uint16_t WSG_OFS = 0x3c0;   // in sound RAM: Z80 83c0-83ff

// Z80 waits (ROM disassembly), left only through an interrupt or another
// CPU's write:
// 00b1 call $0278 / jr $00b1: mailbox poll; $0278 works only when (4010)
//      = $73 and (4018) = 0, else it rewrites (4018) with the value it has
// 0a5f ld a,($8215) / cp c / jr z,$0a5f: waits for the IRQ handler's tick,
//      skipped while ($8215) still equals C (the pass that sees it change
//      runs)
static const uint16_t MAILBOX_CALL = 0x00b1, MAILBOX_JR = 0x00b4;
static const uint16_t MAILBOX_STATE = 0x4010, MAILBOX_BUSY = 0x4018;
static const uint8_t MAILBOX_READY = 0x73;
static const uint16_t TICK_WAIT = 0x0a5f, TICK = 0x8215;

// Z8002 map
static const uint8_t SUB_ROM_PAGES = 0x80;   // 0000-7fff, ROM then zeros
static const uint8_t SHARED_PAGE = 0x80, SHARED_PAGE_END = 0xb0;
static const uint16_t NVI_ENABLE = 0x6000, NVI_ENABLE_END = 0x8000;
static const uint16_t SCROLL_DECODE = 0xc700, HSCROLL = 0xc000, VSCROLL = 0xc100;
static const uint16_t ZERO_PAGE[128] = {};   // unmapped reads give 0 (MAME)

// video RAM, words of memory[] (MAME sprite16 / road16 offsets)
static const uint16_t SPRITE_POS = 0x380, SPRITE_SIZE = 0x780;
static const uint16_t ROAD_X = 0x380, ROAD_X_MASK = 0x3ff, ROAD_PAL_MASK = 0x0f;
// the gear the game drives with (Z8002 8226, found by RAM diff of a low and
// a high gear race): the lever's in a race, the demo car's in the attract
static const uint16_t GEAR_WORD = 0x226 / 2, GEAR_WORD_LOW = 10, GEAR_WORD_HIGH = 5;

polepos::polepos()
  : polepos_rom_z80(polepos_rom_z80_blob), polepos_rom_sub1(polepos_rom_sub1_blob),
    polepos_rom_sub2(polepos_rom_sub2_blob), polepos_alpha_tiles(polepos_alpha_tiles_blob),
    polepos_bg_tiles(polepos_bg_tiles_blob), polepos_sprites16(polepos_sprites16_blob),
    polepos_sprites32(polepos_sprites32_blob), polepos_road(polepos_road_blob),
    polepos_scale(polepos_scale_blob), polepos_alpha_colors(polepos_alpha_colors_blob),
    polepos_bg_colors(polepos_bg_colors_blob), polepos_sprite_colors(polepos_sprite_colors_blob),
    polepos_road_colors(polepos_road_colors_blob), polepos_opaque(polepos_opaque_blob),
    polepos_vpos(polepos_vpos_blob), polepos_engine(polepos_engine_blob), polepos_voice(polepos_voice_blob),
    sound(polepos_wavetable, polepos_engine.data(), polepos_voice.data()) {
  z80Rom = polepos_rom_z80.data();
  subRom[0] = polepos_rom_sub1.data();
  subRom[1] = polepos_rom_sub2.data();
  subRomWords[0] = (uint16_t)polepos_rom_sub1.size();
  subRomWords[1] = (uint16_t)polepos_rom_sub2.size();
  customs.dswa = POLEPOS_DSWA;

  render = Arena::create<Render>();
  render->renderer.attach(polepos_video::Roms{
      polepos_alpha_tiles.data(), polepos_bg_tiles.data(), polepos_sprites16.data(),
      polepos_sprites32.data(), (uint16_t)polepos_sprites32.size(), polepos_road.data(),
      polepos_scale.data(), polepos_alpha_colors.data(), polepos_bg_colors.data(),
      polepos_sprite_colors.data(), polepos_road_colors.data(), polepos_opaque.data(),
      polepos_vpos.data()});
}

void polepos::reset() {
  mappedZ80::reset();
  memset(memory + NVRAM_OFS, 0xff, SNDRAM_OFS - NVRAM_OFS);   // NVRAM default all 1 (MAME)
  latch = 0;
  hscroll = roadVscroll = 0;
  scanline = 0;
  curSub = 0;
  subIrqMask = z80Irq = eiShadow = adcDone = false;
  adcValue = 0;
  z80Debt = 0;
  for (uint8_t i = 0; i < SUBS; i++) {
    sub[i].reset();
    subDebt[i] = 0;
  }
  customs.reset();
  customs.dswb = POLEPOS_DSWB | (input->demoSoundsOff() ? POLEPOS_DSWB_DEMO_OFF : 0);
  controls = PoleposControls();
  sound.enable(false);
  n54.hold(true);   // the latch resets to 0: IOSEL low holds the 54xx
}

// Z8002 reads: ROM, zeros up to 7fff, shared RAM, zeros; writes: shared RAM,
// the rest through subWrite
void polepos::mapSubs() {
  for (uint8_t i = 0; i < SUBS; i++) {
    for (int p = 0; p < Z8002::PAGES; p++) {
      const int words = p * 128;
      const uint16_t *page = ZERO_PAGE;
      if (p < SUB_ROM_PAGES && words < subRomWords[i]) {
        page = subRom[i] + words;
      } else if (p >= SHARED_PAGE && p < SHARED_PAGE_END) {
        page = (const uint16_t *)(memory + SPRITE_OFS) + (p - SHARED_PAGE) * 128;
      }
      pages->read[i][p] = page;
    }
  }
  for (int p = 0; p < Z8002::PAGES; p++) {
    const bool shared = p >= SHARED_PAGE && p < SHARED_PAGE_END;
    pages->write[p] = shared ? (uint16_t *)(memory + SPRITE_OFS) + (p - SHARED_PAGE) * 128 : nullptr;
  }
}

// Allocations guarded: start() runs twice. Z80: ROM, NVRAM (mirrored) and
// sound RAM (WSG registers are plain RAM, mirrored to 8fff) mapped; the
// shared RAM's byte view and I/O left to ioRead / ioWrite.
void polepos::start() {
  if (!tables) {
    tables = Z8002::buildTables(Arena::alloc(Z8002::tablesSize(), 4));
  }
  if (!pages) {
    pages = Arena::alloc<Pages>(1);
  }
  mapSubs();
  for (uint8_t i = 0; i < SUBS; i++) {
    sub[i].attach(Z8002::Bus{this, pages->read[i], pages->write, subWrite}, tables);
  }

  map.mapRead(0x0000, Z80_ROM_END - 1, z80Rom);
  for (uint16_t a = 0x3000; a < 0x4000; a += 0x800) {
    map.mapRead(a, a + 0x7ff, memory + NVRAM_OFS);
    map.mapWrite(a, a + 0x7ff, memory + NVRAM_OFS);
  }
  for (uint16_t a = 0x8000; a < 0x9000; a += 0x400) {
    map.mapRead(a, a + 0x3ff, memory + SNDRAM_OFS);
    map.mapWrite(a, a + 0x3ff, memory + SNDRAM_OFS);
  }
  selectCpu(0, map);
}

// NVI enable (one mask, each CPU clears its own line), scroll registers
void polepos::subWrite(void *ctx, uint16_t addr, uint16_t data, uint16_t mask) {
  polepos &m = *(polepos *)ctx;
  if (addr >= NVI_ENABLE && addr < NVI_ENABLE_END) {
    m.subIrqMask = data & 1;
    if (!m.subIrqMask) {
      m.sub[m.curSub].setNvi(false);
    }
    return;
  }

  uint16_t *reg = nullptr;
  if ((addr & SCROLL_DECODE) == HSCROLL) {
    reg = &m.hscroll;
  } else if ((addr & SCROLL_DECODE) == VSCROLL) {
    reg = &m.roadVscroll;
  }
  if (reg) {
    *reg = (uint16_t)((*reg & ~mask) | (data & mask));
  }
}

void polepos::latchWrite(uint8_t bit, bool on) {
  const uint8_t old = latch;
  latch = on ? (uint8_t)(latch | (1 << bit)) : (uint8_t)(latch & ~(1 << bit));

  switch (bit) {
    case LATCH_IRQON:
      if (!on) {
        z80Irq = false;
      }
      break;
    case LATCH_IOSEL:
      if (!on) {
        customs.resetIo();
      }
      n54.hold(!on);
      break;
    case LATCH_CLSON: sound.enable(on); break;
    case LATCH_RESB:
    case LATCH_RESA: {
      // a released CPU starts from its reset vector
      const uint8_t i = bit - LATCH_RESB;
      if (on && !(old & (1 << bit))) {
        sub[i].reset();
        subDebt[i] = 0;
        game_started = 1;
      }
      break;
    }
    case LATCH_SB0: customs.sb0 = on; break;
    default: break;   // GASEL, CHACL: read from latch
  }
}

uint8_t polepos::ready() const {
  uint8_t r = 0xff;
  if (scanline >= LINE_128V) {
    r ^= READY_128V;
  }
  if (adcDone) {
    r ^= READY_ADC;
  }
  return r;
}

unsigned char polepos::ioRead(unsigned short Addr) {
  if (Addr >= SHARED_Z80 && Addr < SHARED_Z80_END) {
    return memory[(Addr - SHARED_Z80) * 2];   // low byte of the word
  }
  if (Addr >= N06_DATA && Addr < N06_END) {
    return (Addr & N06_CTRL) ? customs.ctrlRead() : customs.dataRead();
  }
  if (Addr >= IO_FIRST && Addr < IO_END && ((Addr >> 8) & 3) == IO_READY) {
    return ready();
  }
  return 0x00;   // unmapped (MAME)
}

void polepos::ioWrite(unsigned short Addr, unsigned char Value) {
  if (Addr >= SHARED_Z80 && Addr < SHARED_Z80_END) {
    memory[(Addr - SHARED_Z80) * 2] = Value;
    return;
  }
  if (Addr >= N06_DATA && Addr < N06_END) {
    if (Addr & N06_CTRL) {
      customs.ctrlWrite(Value);
      return;
    }
    customs.dataWrite(Value);
    if (customs.writes52()) {
      sound.voiceWrite(Value);
    }
    if (customs.writes54()) {
      n54.write(Value, customs.ctrlRead());
    }
    return;
  }
  if (Addr < IO_FIRST || Addr >= IO_END) {
    return;
  }

  switch ((Addr >> 8) & 3) {
    case IO_READY: latchWrite(Addr & 7, Value & 1); break;
    case IO_WATCHDOG: break;
    case IO_ENGINE_LSB: sound.engineLsb(Value); break;
    case IO_ENGINE_MSB: sound.engineMsb(Value); break;
  }
}

// ADC0804: a write starts a conversion of the pedal GASEL selects
void polepos::outZ80(unsigned short Port, unsigned char) {
  if ((Port & 0xff) != ADC_PORT) {
    return;
  }
  adcValue = (latch & (1 << LATCH_GASEL)) ? customs.in.accel : customs.in.brake;
  adcDone = true;
}

unsigned char polepos::inZ80(unsigned short Port) {
  if ((Port & 0xff) != ADC_PORT) {
    return 0xff;
  }
  adcDone = false;
  return adcValue;
}

bool polepos::z80Idle(const Z80 &z) const {
  if (z80Irq) {
    return false;
  }
  if (z.IFF & IFF_HALT) {
    return true;
  }
  const uint16_t pc = z.PC.W;
  if (pc == TICK_WAIT) {
    return memory[SNDRAM_OFS + (TICK & 0x3ff)] == z.BC.B.l;
  }
  if (pc != MAILBOX_CALL && pc != MAILBOX_JR) {
    return false;
  }
  const uint8_t state = memory[(MAILBOX_STATE - SHARED_Z80) * 2];
  const uint8_t busy = memory[(MAILBOX_BUSY - SHARED_Z80) * 2];
  return state != MAILBOX_READY ? busy == 0 : busy != 0;
}

// Runs the Z80 for a slice; the overshoot is carried to the next one. The
// IRQ line stays asserted until the game clears latch b0. A wait loop is
// skipped up to the next NMI or the slice end: only interrupts (IRQ at a
// slice start) and the other CPUs (between slices) end it.
void polepos::runZ80(int32_t cycles) {
  int32_t left = cycles - z80Debt;
  selectCpu(0, map);
  Z80 &z = cpu[0];

  while (left > 0) {
    if (z80Irq && (z.IFF & IFF_1) && !eiShadow) {
      IntZ80(&z, INT_RST38);
      left -= IRQ_ACK_CYCLES;
    }
    if (z80Idle(z)) {
      const int32_t skip = customs.cyclesToNmi(left);
      left -= skip;
      eiShadow = false;
      if (customs.nmiDue(skip)) {
        IntZ80(&z, INT_NMI);
      }
      continue;
    }

    const uint8_t wasOn = z.IFF & IFF_1;
    const int used = z80StepCycles(z);
    left -= used;
    eiShadow = !wasOn && (z.IFF & IFF_1);
    if (customs.nmiDue(used)) {
      IntZ80(&z, INT_NMI);
    }
  }
  z80Debt = -left;
}

// A CPU held in reset (latch b4 / b5 low) does not run.
void polepos::runSub(uint8_t i, int32_t cycles) {
  if (!(latch & (1 << (LATCH_RESB + i)))) {
    return;
  }
  const int32_t left = cycles - subDebt[i];
  if (left <= 0) {
    subDebt[i] = -left;
    return;
  }
  curSub = i;
  subDebt[i] = sub[i].run(left) - left;
}

void polepos::run_frame(void) {
  customs.in = poleposMapInput(input->buttons_get(), controls);
  for (scanline = 0; scanline < LINES; scanline++) {
    if ((scanline == IRQ_LINE_A || scanline == IRQ_LINE_B) && (latch & (1 << LATCH_IRQON))) {
      z80Irq = true;
    }
    if (scanline == NVI_LINE) {
      publishVideo();
    }
    if (scanline == NVI_LINE && subIrqMask) {
      sub[0].setNvi(true);
      sub[1].setNvi(true);
    }
    if (scanline % SLICE_LINES) {
      continue;
    }

    runZ80(SLICE_CYCLES);
    runSub(0, SLICE_CYCLES);
    runSub(1, SLICE_CYCLES);
  }
}

// sprite and road registers at the vblank (the sub CPUs rewrite them in the NVI)
void polepos::publishVideo() {
  const uint16_t *sprite16 = (const uint16_t *)(memory + SPRITE_OFS);
  const uint16_t *road16 = (const uint16_t *)(memory + ROAD_OFS);
  render->published.publish([&](polepos_video::VideoState &v) {
    memcpy(v.spritePos, sprite16 + SPRITE_POS, sizeof(v.spritePos));
    memcpy(v.spriteSize, sprite16 + SPRITE_SIZE, sizeof(v.spriteSize));
    for (int i = 0; i < polepos_video::ROAD_PALS; i++) {
      v.roadPal[i] = road16[i] & ROAD_PAL_MASK;
    }
    for (int i = 0; i < polepos_video::ROAD_LINES; i++) {
      v.roadX[i] = road16[ROAD_X + i] & ROAD_X_MASK;
    }
    v.hscroll = hscroll;
    v.roadVscroll = roadVscroll;
    v.chacl = latch & (1 << LATCH_CHACL);
    const uint16_t gear = sprite16[GEAR_WORD];   // garbage until the first race
    v.gear = gear == GEAR_WORD_LOW    ? polepos_video::GEAR_LOW
             : gear == GEAR_WORD_HIGH ? polepos_video::GEAR_HIGH
                                      : polepos_video::GEAR_NONE;
  });
}

// board sound plus the 54xx, per 24 kHz sample (audio core). The 54xx
// (brake, crash) 6 dB under MAME's balance (see MIX_WSG in polepos_sound.cpp)
static const int N54_DIVISOR = 2;

void polepos::renderAudio(int16_t *out, int n) {
  sound.render(memory + SNDRAM_OFS + WSG_OFS, out, n);
  for (int i = 0; i < n; i++) {
    out[i] = audioClamp(out[i] + n54.render() / N54_DIVISOR, AUDIO_MAX);
  }
}

void polepos::prepare_frame(void) {
  render->published.read(render->video);
  render->renderer.prepare(render->video);
}

void polepos::render_row(short row) {
  render->renderer.render(frame_buffer, row, render->video, (const uint16_t *)(memory + ALPHA_OFS),
                          (const uint16_t *)(memory + VIEW_OFS));
}

#ifdef LED_PIN
// from logos/polepos.png: red and orange letters, blue shadow
static constexpr CRGB POLEPOS_LED_RED = CRGB(0xff1f43);
static constexpr CRGB POLEPOS_LED_ORANGE = CRGB(0xff7000);
static constexpr CRGB POLEPOS_LED_BLUE = CRGB(0x1f70e0);

const CRGB polepos::MENU_LEDS[NUM_LEDS] = {
    POLEPOS_LED_BLUE, POLEPOS_LED_ORANGE, POLEPOS_LED_RED, POLEPOS_LED_RED,
    POLEPOS_LED_RED, POLEPOS_LED_ORANGE, POLEPOS_LED_BLUE};

// gas (FIRE): an orange dot with a red trail runs over blue, a step every
// 6 frames in low gear, every 2 in high; else the menu colors
static constexpr LedDotFx GAS_LOW = {6, LedPath::WRAP_TRAIL, POLEPOS_LED_ORANGE, POLEPOS_LED_RED,
                                     {POLEPOS_LED_BLUE, POLEPOS_LED_BLUE, POLEPOS_LED_BLUE, POLEPOS_LED_BLUE,
                                      POLEPOS_LED_BLUE, POLEPOS_LED_BLUE, POLEPOS_LED_BLUE}};
static constexpr LedDotFx GAS_HIGH = {2, LedPath::WRAP_TRAIL, POLEPOS_LED_ORANGE, POLEPOS_LED_RED,
                                      {POLEPOS_LED_BLUE, POLEPOS_LED_BLUE, POLEPOS_LED_BLUE, POLEPOS_LED_BLUE,
                                       POLEPOS_LED_BLUE, POLEPOS_LED_BLUE, POLEPOS_LED_BLUE}};

void polepos::gameLeds(CRGB *leds) {
  if (!(input->buttons_get() & BUTTON_FIRE)) {
    ledShow(leds, MENU_LEDS);
    return;
  }
  ledDot(leds, led_state, controls.high ? GAS_HIGH : GAS_LOW);
}
#endif

#endif // GAME_POLEPOS
