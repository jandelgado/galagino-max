// Waveshare RP2350-PiZero: HDMI socket on GPIO 32..39, P on the even pin,
// 200R in series, no transmitter IC. HSTX does not reach these pins, so the
// picture needs PIO (pins as pico-galagino's dviConfig_WaveShareRp2350).
// Pins only for now: the video define follows once the PIO DVI test image
// (ports/rp2350/dvi_pio_test) has passed.
#ifndef HAL_BOARD_WAVESHARE_RP2350_PIZERO_H
#define HAL_BOARD_WAVESHARE_RP2350_PIZERO_H

#ifndef DVI_PIO_D0_PIN
#define DVI_PIO_D0_PIN  36
#endif
#ifndef DVI_PIO_D1_PIN
#define DVI_PIO_D1_PIN  34
#endif
#ifndef DVI_PIO_D2_PIN
#define DVI_PIO_D2_PIN  32
#endif
#ifndef DVI_PIO_CK_PIN
#define DVI_PIO_CK_PIN  38
#endif
// 640x480 60 Hz: 25.2 MHz pixel clock, one TMDS bit per system clock
#ifndef GALAGINO_CLOCK_KHZ
#define GALAGINO_CLOCK_KHZ 252000
#endif

#endif
