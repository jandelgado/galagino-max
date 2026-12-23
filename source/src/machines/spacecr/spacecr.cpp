#include "../../catalog.h"
#ifdef GAME_SPACECR

#include "spacecr.h"
#include "spacecr_dipswitches.h"
#include "spacecr_logo.h"
#include "spacecr_main_rom.h"
#include "spacecr_sound_rom.h"
#include "spacecr_gfx_rom.h"
#include "spacecr_draw_order.h"

// IN0 active low
static constexpr uint8_t SPACECR_IN0_LEFT = 0x01, SPACECR_IN0_RIGHT = 0x02,
                         SPACECR_IN0_FIRE = 0x10, SPACECR_IN0_CONTINUE = 0x20;
// Idle loops (ROM dump), 67 % main and 17 % sound of all host instructions:
// main  23c4 ei / 23c5 call $07ce (ld a,($843d) / and 7 / ret z / ...) /
//       nop x3 / jp $23c5: waits for the vblank IRQ to set a task bit
// sound 03d7 ld a,($4009) / and a / jr z,$03d7: waits for the NMI handler
//       to store a command
static constexpr uint16_t SPACECR_MAIN_IDLE_PC = 0x23c5, SPACECR_MAIN_IDLE_FLAG = 0x043d;
static constexpr uint8_t SPACECR_MAIN_IDLE_MASK = 0x07;
// $07ce with a task bit set calls handlers that return at once while these
// bits are clear: $0861, $086f, $0893 test $843c, $0995 $843d, $0a28 $843e
static constexpr elevator::IdleTask SPACECR_MAIN_IDLE_TASKS[] = {
    {0x043c, 0x07}, {0x043d, 0x08}, {0x043e, 0x10}, {0, 0}};
static constexpr uint16_t SPACECR_SOUND_IDLE_PC = 0x03d7, SPACECR_SOUND_IDLE_FLAG = 0x0009;

// MAME spacecr_prot_r, read at pc 368a and 36a6
static constexpr uint16_t SPACECR_PROT_ADDR = 0xd48b;

spacecr::spacecr()
  : elevator(spacecr_main_rom_blob, spacecr_sound_rom_blob, spacecr_gfx_rom_blob,
             spacecr_draw_order_blob,
             Variant{SPACECR_MAIN_IDLE_PC, SPACECR_MAIN_IDLE_FLAG, SPACECR_MAIN_IDLE_MASK,
                     SPACECR_SOUND_IDLE_PC, SPACECR_SOUND_IDLE_FLAG, 0xff, SPACECR_DSW1,
                     SPACECR_DSW2, SPACECR_DSW3, ROT90, JUMP_NONE, COLLISION,
                     SPACECR_MAIN_IDLE_TASKS}) { }

const Logo &spacecr::logo(void) {
  return spacecr_logo;
}

void spacecr::reset() {
  elevator::reset();
  protection = 0;
}

// d48b is in the I/O page (unmapped): only the main CPU reaches it
unsigned char spacecr::ioRead(unsigned short Addr) {
  if (Addr == SPACECR_PROT_ADDR && current_cpu == 0) {
    protection ^= 0xff;
    return protection;
  }
  return elevator::ioRead(Addr);
}

// START (or B) also presses "continue"
uint8_t spacecr::in0(void) {
  const unsigned int keys = input->buttons_get();
  uint8_t v = 0xff;
  if (keys & BUTTON_LEFT) { v &= ~SPACECR_IN0_LEFT; }
  if (keys & BUTTON_RIGHT) { v &= ~SPACECR_IN0_RIGHT; }
  if (keys & (BUTTON_FIRE | BUTTON_A)) { v &= ~SPACECR_IN0_FIRE; }
  if (keys & (BUTTON_START | BUTTON_B)) { v &= ~SPACECR_IN0_CONTINUE; }
  return v;
}

// IN3: coin 3 active low (MAME COMMON_IN3(IP_ACTIVE_LOW)), not wired
uint8_t spacecr::in3(void) {
  return 0xff;
}

#ifdef LED_PIN
// logo colors (logos/spacecr.png): white letters, red-brown shadow
static constexpr CRGB SPACECR_LED_WHITE(0xffffff), SPACECR_LED_RED(0x782419),
    SPACECR_LED_DARK(0x3a0e09);

const CRGB spacecr::MENU_LEDS[NUM_LEDS] = {
    SPACECR_LED_DARK, SPACECR_LED_RED, SPACECR_LED_WHITE, SPACECR_LED_WHITE,
    SPACECR_LED_WHITE, SPACECR_LED_RED, SPACECR_LED_DARK};

// solid white while FIRE is held
void spacecr::gameLeds(CRGB *leds) {
  ledSolidIf(leds, input->buttons_get() & BUTTON_FIRE, SPACECR_LED_WHITE, MENU_LEDS);
}
#endif

#endif
