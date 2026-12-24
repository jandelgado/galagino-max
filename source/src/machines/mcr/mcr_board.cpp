#include "../../catalog.h"
#if defined(GAME_TRON) || defined(GAME_DOTRON) || defined(GAME_SHOLLOW) || defined(GAME_TAPPER)

#include "mcr_board.h"
#include "../../emulation/z80_step.h"
#include <string.h>

static const int SLICES = 240;
static const int SOUND_CYCLES = 33333;  // 16 MHz / 8 per 60 Hz field

// CTC triggers (mcr_interrupt): trg2 = VBLANK every field, trg3 = 30 Hz frame
static const uint8_t CTC_VBLANK = 2, CTC_FRAME = 3;

// main CPU I/O ports
static const uint8_t PORT_INPUT_LAST = 4;  // SSIO input ports 0-4
static const uint8_t PORT_SSIO_STATUS = 0x07;
static const uint8_t PORT_LATCH = 0x1c;  // 1c-1f
static const uint8_t PORT_CTC = 0xf0;    // f0-f3

static const uint8_t LED_FLASH_FRAMES = 4;

mcrBoard::mcrBoard(const Layout &layout, const uint8_t *ssio_gain)
  : layout(layout), ssio_gain(ssio_gain) { }

void mcrBoard::reset() {
  machineBase::reset();
  memset(memory + MCR_MEM_NVRAM, 0xff, NVRAM_MASK + 1);  // NVRAM_DEFAULT_ALL_1
  memset(palette9, 0, sizeof(palette9));
  ctc.reset();
  ssio.attach(sound_rom, layout.sound_rom_size, memory + MCR_MEM_SSIO, ssio_gain);
  ssio.reset();
  odd_field = false;
  main_debt = 0;
  ctc_pending = 0;
  last_command = 0;
  led_flash = 0;
}

// Sound CPU: the SSIO board maps its ROM and RAM.
void mcrBoard::start() {
  ssio.mapMemory(maps[1]);
  selectCpu(0, maps[0]);
}

unsigned char HAL_HOT_CODE mcrBoard::inZ80(unsigned short Port) {
  const uint8_t p = Port & 0xff;
  if ((p & 0xf0) == PORT_CTC) {
    return ctc.read(p & 3);
  }
  if (p < 0x20 && (p & 7) <= PORT_INPUT_LAST) {
    return read_input(p & 7);
  }
  if (p < 0x20 && (p & 7) == PORT_SSIO_STATUS) {
    return ssio.status();
  }
  return 0xff;
}

// writes 00-07 (SSIO outputs: coin meters, flip, lamps) and e0/e8 are ignored
void HAL_HOT_CODE mcrBoard::outZ80(unsigned short Port, unsigned char Value) {
  const uint8_t p = Port & 0xff;
  if ((p & 0xfc) == PORT_LATCH) {
    ssio.latch(p & 3, Value);
    if (p == PORT_LATCH && Value != last_command) {
      last_command = Value;
      led_flash = LED_FLASH_FRAMES;
    }
    return;
  }
  if ((p & 0xfc) == PORT_CTC) {
    ctc.write(p & 3, Value);
  }
}

// ── emulation core ──

static uint16_t rgb565(uint16_t c9) {
  // xRBG 9 bit: R bits 6-8, G bits 0-2, B bits 3-5, each pal3bit
  const uint8_t r3 = (c9 >> 6) & 7, g3 = c9 & 7, b3 = (c9 >> 3) & 7;
  const uint8_t r = (r3 << 5) | (r3 << 2) | (r3 >> 1);
  const uint8_t g = (g3 << 5) | (g3 << 2) | (g3 >> 1);
  const uint8_t b = (b3 << 5) | (b3 << 2) | (b3 >> 1);
  const uint16_t v = ((r >> 3) << 11) | ((g >> 2) << 5) | (b >> 3);
  return (uint16_t)((v << 8) | (v >> 8));
}

// Latch what render reads where MAME draws (VIDEO_UPDATE_BEFORE_VBLANK of
// the 30 Hz frame, as trg3 is due).
void mcrBoard::publish_video() {
  vblank.publish([this](VideoState &s) {
    memcpy(s.tiles, memory + MCR_MEM_VIDEO, sizeof(s.tiles));
    memcpy(s.sprites, memory + MCR_MEM_SPRITES, sizeof(s.sprites));
    for (int i = 0; i < COLORS; i++) {
      s.pal[i] = rgb565(palette9[i]);
    }
  });
}

void HAL_HOT_CODE mcrBoard::run_frame(void) {
  ctc.trigger(CTC_VBLANK);
  if (!odd_field) {
    ctc.trigger(CTC_FRAME);
  }
  odd_field = !odd_field;
  if (led_flash) {
    led_flash--;
  }
  update_controls();

  const int main_cycles = layout.main_cycles;
  const int ctc_batch = layout.ctc_batch;
  const uint16_t wait_pc = layout.wait_pc;
  const int wait_cycles = layout.wait_cycles;
  const uint8_t *wait_flag = memory + MCR_MEM_NVRAM + (layout.wait_flag & NVRAM_MASK);

  Z80 &z = cpu[0];
  for (int slice = 0; slice < SLICES; slice++) {
    selectCpu(0, maps[0]);
    main_debt += (slice + 1) * main_cycles / SLICES - slice * main_cycles / SLICES;
    while (main_debt > 0) {
      if (ctc.irq() && z80IrqReady(z)) {
        IntZ80(&z, ctc.ack());
        game_started = 1;
      }
      int used;
      if (z.PC.W == wait_pc && wait_cycles && !*wait_flag) {
        used = wait_cycles;
        z80EndShadow(z);
      } else {
        used = z80StepCycles(z);
      }
      main_debt -= used;
      ctc_pending += used;
      if (ctc_pending < ctc_batch) {
        continue;
      }
      ctc.tick(ctc_pending);
      ctc_pending = 0;
      if (ctc.zc(0)) {
        ctc.trigger(1);  // ZC/TO0 -> CLK/TRG1
      }
    }

    selectCpu(1, maps[1]);
    ssio.run(cpu[1], (slice + 1) * SOUND_CYCLES / SLICES - slice * SOUND_CYCLES / SLICES);
  }
  selectCpu(0, maps[0]);

  // not at the start of the next frame: the video core reads then
  if (!odd_field) {
    publish_video();
  }
}

// ── video core ──

void mcrBoard::prepare_frame(void) {
  vblank.read(video);
}

// ── audio, video core ──

void mcrBoard::renderAudio(int16_t *out, int n) {
  ssio.render(out, n);
  audioClampAll(out, n, AUDIO_MAX);
}

#endif
