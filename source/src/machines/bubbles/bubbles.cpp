#include "../../catalog.h"
#ifdef GAME_BUBBLES

#include "bubbles.h"

// romMain/romSound unpack before hw's Arena::alloc calls (member order).
// The three allocs are unordered among themselves; every order fits.
bubbles::bubbles()
  : williams(hw, fit(BUBBLES_COLUMNS, BUBBLES_COLUMNS_256)),
    bubbles_rom_main(bubbles_rom_main_blob), bubbles_rom_sound(bubbles_rom_sound_blob),
    romMain(bubbles_rom_main.data()), romSound(bubbles_rom_sound.data()),
    hw(Arena::create<WilliamsBoard::Ram>(), Arena::alloc(Scanout::BUF_BYTES),
       Arena::alloc(Scanout::BUF_BYTES), romMain, romSound) {}

#ifdef LED_PIN
// colors from logos/bubbles.png: light blue, steel blue, white
const CRGB bubbles::MENU_LEDS[NUM_LEDS] = { CRGB(0x96a8bc), CRGB(0xc8dff3), CRGB(0xffffff),
    CRGB(0xc8dff3), CRGB(0xffffff), CRGB(0xc8dff3), CRGB(0x96a8bc) };

// menu colors, scaled by the DAC swing: LEDs pulse with the sound
void bubbles::gameLeds(CRGB *leds) {
  ledShow(leds, MENU_LEDS);
  const int swing = abs((int)hw.sound().dac() - 0x80);  // 0..128
  for (int i = 0; i < NUM_LEDS; i++) {
    leds[i].nscale8(64 + swing);
  }
}
#endif

#endif // GAME_BUBBLES
