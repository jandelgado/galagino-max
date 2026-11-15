#include "../../catalog.h"
#ifdef GAME_ROBOTRON

#include "robotron.h"

// romMain/romSound unpack before hw's Arena::alloc calls (member order).
// The three allocs are unordered among themselves; every order fits.
robotron::robotron()
  : williams(hw, fit(ROBOTRON_COLUMNS, ROBOTRON_COLUMNS_256)),
    robotron_rom_main(robotron_rom_main_blob), robotron_rom_sound(robotron_rom_sound_blob),
    romMain(robotron_rom_main.data()), romSound(robotron_rom_sound.data()),
    hw(Arena::alloc(WilliamsBoard::RAM_SIZE), Arena::alloc(Scanout::BUF_BYTES),
       Arena::alloc(Scanout::BUF_BYTES), romMain, romSound) {}

#ifdef LED_PIN
// colors from logos/robotron.png: red, yellow
const CRGB robotron::MENU_LEDS[NUM_LEDS] = { CRGB(0xff0000), CRGB(0xffff00), CRGB(0xff0000),
    CRGB(0xffff00), CRGB(0xff0000), CRGB(0xffff00), CRGB(0xff0000) };

// menu colors, scaled by the DAC swing: LEDs pulse with the sound
void robotron::gameLeds(CRGB *leds) {
  ledShow(leds, MENU_LEDS);
  const int swing = abs((int)hw.sound().dac() - 0x80);  // 0..128
  for (int i = 0; i < NUM_LEDS; i++) {
    leds[i].nscale8(64 + swing);
  }
}
#endif

#endif // GAME_ROBOTRON
