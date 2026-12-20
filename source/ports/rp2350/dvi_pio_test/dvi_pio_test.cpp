// PIO DVI test image for boards whose HDMI socket is not on the HSTX pins
// (Waveshare RP2350-PiZero: GPIO 32..39). Colour bars on top, a grey ramp
// below, 1 px white frame, 640x480 60 Hz. Bare metal (no FreeRTOS, no
// galagino), so it separates wiring and TV problems from the emulator.
// Prints the measured frame rate on USB serial once per second.
//
//   lane line tables --DMA ping/pong--> PIO0 SM0..2 tmds_data --> D0..D2
//   (one word = 2 symbols)                 SM3 tmds_clock    --> CK
//
// Each lane has two chained DMA channels, one scan line per transfer. When
// lane 0's channel finishes, its IRQ requeues the finished channel of every
// lane to the line two ahead: a whole line (8000 cycles) of slack.
#include <stdio.h>
#include "pico/stdlib.h"
#include "hardware/clocks.h"
#include "hardware/dma.h"
#include "hardware/gpio.h"
#include "hardware/irq.h"
#include "hardware/pio.h"
#include "hardware/vreg.h"
#include "hardware/structs/bus_ctrl.h"
#include "hal/rp2350/hdmi_line.h"
#include "hal/rp2350/pio/tmds_lane.h"
#include "tmds_serialiser.pio.h"
#include BOARD_PROFILE

namespace {

using hal::tmds::LANE_WORDS;
using hal::tmds::LINE_CLOCKS;

const uint32_t LANES = 3;
const uint32_t V_FRONT_PORCH = 10;
const uint32_t V_SYNC_WIDTH = 2;
const uint32_t V_BACK_PORCH = 33;
const uint32_t V_ACTIVE = 480;
const uint32_t V_BLANK = V_FRONT_PORCH + V_SYNC_WIDTH + V_BACK_PORCH;
const uint32_t V_TOTAL = V_BLANK + V_ACTIVE;
const uint32_t H_BLANK = hal::hstx::H_FRONT_PORCH + hal::hstx::H_SYNC_WIDTH + hal::hstx::H_BACK_PORCH;
const uint32_t PIO_GPIO_BASE = 16;  // pins 32..39 need the upper PIO window
const uint32_t SYMBOLS_PER_WORD = 20;
const uint32_t CLOCK_SM = LANES;

typedef uint32_t LaneLine[LANES][LANE_WORDS];

// lane words of one scan line for each kind of line
LaneLine blank_vsync_off;
LaneLine blank_vsync_on;
LaneLine line_frame;
LaneLine line_bars;
LaneLine line_ramp;

const PIO pio = pio0;
const uint32_t lane_pin[LANES] = {DVI_PIO_D0_PIN, DVI_PIO_D1_PIN, DVI_PIO_D2_PIN};
int ch[2][LANES];  // [ping or pong][lane]
uint32_t dma_pong = 0;
uint32_t v_scanline = 2;  // ping and pong are queued before the first IRQ
volatile uint32_t frames;

const LaneLine *__not_in_flash_func(buildLine)(uint32_t line, uint32_t buffer) {
  (void)buffer;
  if (line >= V_FRONT_PORCH && line < V_FRONT_PORCH + V_SYNC_WIDTH) {
    return &blank_vsync_on;
  }
  if (line < V_BLANK) {
    return &blank_vsync_off;
  }

  const uint32_t active = line - V_BLANK;
  if (active == 0 || active == V_ACTIVE - 1) {
    return &line_frame;
  }
  return active < V_ACTIVE / 2 ? &line_bars : &line_ramp;
}

void __not_in_flash_func(scanoutIrq)(void) {
  const uint32_t done = dma_pong;
  dma_hw->ints0 = 1u << ch[done][0];
  dma_pong ^= 1u;

  // lanes 1 and 2 finish a few cycles after lane 0: never rewrite a busy channel
  const LaneLine *src = buildLine(v_scanline, done);
  for (uint32_t lane = 0; lane < LANES; lane++) {
    dma_channel_hw_t *c = &dma_hw->ch[ch[done][lane]];
    while (c->ctrl_trig & DMA_CH0_CTRL_TRIG_BUSY_BITS) {
    }
    c->read_addr = (uintptr_t)(*src)[lane];
    c->transfer_count = LANE_WORDS;
  }

  v_scanline++;
  if (v_scanline == V_TOTAL) {
    v_scanline = 0;
    frames++;
  }
}

// One line as HSTX raw words (one per pixel clock), then split per lane.
// pixels: 640 RGB888 values, or nullptr for a blank line.
void encodeLine(LaneLine *out, bool vsync, const uint32_t *pixels) {
  using namespace hal::hstx;
  static uint32_t raw[LINE_CLOCKS];
  const uint32_t idle = vsync ? SYNC_V0_H1 : SYNC_V1_H1;
  const uint32_t pulse = vsync ? SYNC_V0_H0 : SYNC_V1_H0;

  for (uint32_t x = 0; x < LINE_CLOCKS; x++) {
    const bool inSync = x >= H_FRONT_PORCH && x < H_FRONT_PORCH + H_SYNC_WIDTH;
    raw[x] = inSync ? pulse : idle;
  }

  // the encoder's running disparity starts at 0 after every control period
  if (pixels) {
    int32_t disparity[LANES] = {0, 0, 0};
    for (uint32_t x = 0; x < H_ACTIVE; x++) {
      const uint32_t rgb = pixels[x];
      const uint32_t b = hal::tmds::encode((uint8_t)rgb, &disparity[0]);
      const uint32_t g = hal::tmds::encode((uint8_t)(rgb >> 8), &disparity[1]);
      const uint32_t r = hal::tmds::encode((uint8_t)(rgb >> 16), &disparity[2]);
      raw[H_BLANK + x] = b | (g << 10) | (r << 20);
    }
  }

  hal::tmds::splitLanes(raw, LINE_CLOCKS, (*out)[0], (*out)[1], (*out)[2]);
}

void drawLines(void) {
  // white, yellow, cyan, green, magenta, red, blue, black
  static const uint32_t BARS[8] = {0xffffff, 0xffff00, 0x00ffff, 0x00ff00,
                                   0xff00ff, 0xff0000, 0x0000ff, 0x000000};
  const uint32_t white = 0xffffff;
  static uint32_t frame[hal::hstx::H_ACTIVE], bars[hal::hstx::H_ACTIVE], ramp[hal::hstx::H_ACTIVE];

  for (uint32_t x = 0; x < hal::hstx::H_ACTIVE; x++) {
    const bool edge = x == 0 || x == hal::hstx::H_ACTIVE - 1;
    const uint32_t grey = x * 256 / hal::hstx::H_ACTIVE;
    frame[x] = white;
    bars[x] = edge ? white : BARS[x / (hal::hstx::H_ACTIVE / 8)];
    ramp[x] = edge ? white : (grey << 16 | grey << 8 | grey);
  }

  encodeLine(&blank_vsync_off, false, nullptr);
  encodeLine(&blank_vsync_on, true, nullptr);
  encodeLine(&line_frame, false, frame);
  encodeLine(&line_bars, false, bars);
  encodeLine(&line_ramp, false, ramp);
}

void padSetup(uint32_t pin) {
  // as libdvi: weak, slow edges against ringing through the 200R
  for (uint32_t p = pin; p < pin + 2; p++) {
    pio_gpio_init(pio, p);
    gpio_set_drive_strength(p, GPIO_DRIVE_STRENGTH_2MA);
    gpio_set_slew_rate(p, GPIO_SLEW_RATE_SLOW);
    gpio_set_input_enabled(p, false);
  }
}

void pioSetup(void) {
  pio_set_gpio_base(pio, PIO_GPIO_BASE);
  const uint32_t data_at = pio_add_program(pio, &tmds_data_program);
  const uint32_t clock_at = pio_add_program(pio, &tmds_clock_program);

  for (uint32_t lane = 0; lane < LANES; lane++) {
    const uint32_t pin = lane_pin[lane];
    pio_sm_config c = tmds_data_program_get_default_config(data_at);
    sm_config_set_sideset_pin_base(&c, pin);
    sm_config_set_out_shift(&c, true, true, SYMBOLS_PER_WORD);
    sm_config_set_fifo_join(&c, PIO_FIFO_JOIN_TX);
    sm_config_set_clkdiv_int_frac(&c, 1, 0);
    padSetup(pin);
    pio_sm_set_consecutive_pindirs(pio, lane, pin, 2, true);
    pio_sm_init(pio, lane, data_at, &c);
  }

  pio_sm_config c = tmds_clock_program_get_default_config(clock_at);
  sm_config_set_sideset_pin_base(&c, DVI_PIO_CK_PIN);
  sm_config_set_clkdiv_int_frac(&c, 1, 0);
  padSetup(DVI_PIO_CK_PIN);
  pio_sm_set_consecutive_pindirs(pio, CLOCK_SM, DVI_PIO_CK_PIN, 2, true);
  pio_sm_init(pio, CLOCK_SM, clock_at, &c);
}

void dmaSetup(void) {
  for (uint32_t lane = 0; lane < LANES; lane++) {
    ch[0][lane] = dma_claim_unused_channel(true);
    ch[1][lane] = dma_claim_unused_channel(true);
  }

  // ping and pong both carry blank lines 0 and 1
  for (uint32_t lane = 0; lane < LANES; lane++) {
    for (uint32_t b = 0; b < 2; b++) {
      dma_channel_config c = dma_channel_get_default_config(ch[b][lane]);
      channel_config_set_chain_to(&c, ch[b ^ 1u][lane]);
      channel_config_set_dreq(&c, pio_get_dreq(pio, lane, true));
      dma_channel_configure(ch[b][lane], &c, &pio->txf[lane], blank_vsync_off[lane], LANE_WORDS,
                            false);
    }
  }

  dma_hw->ints0 = (1u << ch[0][0]) | (1u << ch[1][0]);
  dma_hw->inte0 = (1u << ch[0][0]) | (1u << ch[1][0]);
  irq_set_exclusive_handler(DMA_IRQ_0, scanoutIrq);
  irq_set_priority(DMA_IRQ_0, PICO_HIGHEST_IRQ_PRIORITY);
  irq_set_enabled(DMA_IRQ_0, true);
  bus_ctrl_hw->priority = BUSCTRL_BUS_PRIORITY_DMA_W_BITS | BUSCTRL_BUS_PRIORITY_DMA_R_BITS;
}

void start(void) {
  // fill the FIFOs first, then start all four serialisers on the same clock
  dma_start_channel_mask((1u << ch[0][0]) | (1u << ch[0][1]) | (1u << ch[0][2]));
  for (uint32_t lane = 0; lane < LANES; lane++) {
    while (!pio_sm_is_tx_fifo_full(pio, lane)) {
    }
  }
  pio_enable_sm_mask_in_sync(pio, 0xfu);
}

} // namespace

int main(void) {
  vreg_set_voltage(VREG_VOLTAGE_1_20);
  sleep_ms(2);
  set_sys_clock_khz(GALAGINO_CLOCK_KHZ, true);
  stdio_init_all();

  drawLines();
  pioSetup();
  dmaSetup();
  start();

  uint32_t last = frames;
  uint64_t last_us = time_us_64();
  for (;;) {
    sleep_ms(1000);
    const uint32_t now = frames;
    const uint64_t now_us = time_us_64();
    const uint32_t tenths = (uint32_t)((uint64_t)(now - last) * 10000000u / (now_us - last_us));
    printf("fps %u.%u clk_sys %u kHz\n", (unsigned)(tenths / 10), (unsigned)(tenths % 10),
           (unsigned)frequency_count_khz(CLOCKS_FC0_SRC_VALUE_CLK_SYS));
    last = now;
    last_us = now_us;
  }
}
