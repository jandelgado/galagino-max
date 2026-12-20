// Waveshare RP2350-PiZero: HDMI socket on GPIO 32..39, P on the even pin,
// 200R in series, no transmitter IC. HSTX does not reach these pins, so the
// picture needs PIO (pins as pico-galagino's dviConfig_WaveShareRp2350),
// sound over the same cable. No radio: input is a Nunchuk on I2C1 GPIO 2/3
// (header pins 3/5); -D GPIO_BUTTONS: buttons to ground on the 40-pin
// header with internal pull-ups instead (not tried on the board yet).
#ifndef HAL_BOARD_WAVESHARE_RP2350_PIZERO_H
#define HAL_BOARD_WAVESHARE_RP2350_PIZERO_H

#ifndef HAL_VIDEO_CHOSEN
#define HAL_VIDEO_DVI_PIO
#endif
#ifndef HAL_AUDIO_CHOSEN
#define HAL_AUDIO_DVI
#endif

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
// 2x wide, rows repeated to 1.5x (PIO: no blend, see pio/scanout_pio.cpp)
#ifndef DVI_SCALE
#define DVI_SCALE       2
#endif
#if !defined(GPIO_BUTTONS) && !defined(GALAGINO_CONTROLLER) && !defined(NUNCHUCK_INPUT)
#define NUNCHUCK_INPUT
#endif
#ifndef NUNCHUCK_SDA
#define NUNCHUCK_SDA    2
#endif
#ifndef NUNCHUCK_SCL
#define NUNCHUCK_SCL    3
#endif
#ifndef NUNCHUCK_I2C_PORT
#define NUNCHUCK_I2C_PORT 1
#endif
#ifndef NUNCHUCK_MOVE_THRESHOLD
#define NUNCHUCK_MOVE_THRESHOLD 30 // stick dead zone
#endif
#ifndef NUNCHUCK_UPDATE_MS
#define NUNCHUCK_UPDATE_MS 16  // every frame: input lag 16-33 ms
#endif
#ifdef GPIO_BUTTONS
  #ifndef BTN_LEFT_PIN
  #define BTN_LEFT_PIN    5
  #endif
  #ifndef BTN_RIGHT_PIN
  #define BTN_RIGHT_PIN   6
  #endif
  #ifndef BTN_UP_PIN
  #define BTN_UP_PIN      13
  #endif
  #ifndef BTN_DOWN_PIN
  #define BTN_DOWN_PIN    26
  #endif
  #ifndef BTN_FIRE_PIN
  #define BTN_FIRE_PIN    16
  #endif
  #ifndef BTN_START_PIN
  #define BTN_START_PIN   17
  #endif
  #ifndef BTN_COIN_PIN
  #define BTN_COIN_PIN    27
  #endif
#endif

#endif // HAL_BOARD_WAVESHARE_RP2350_PIZERO_H
