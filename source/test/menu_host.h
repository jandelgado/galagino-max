#ifndef MENU_HOST_H
#define MENU_HOST_H

// Host stubs of the menu tests: logo i decodes to one color, (i + 2) << 8,
// which only the highlighted logo shows (the others render grey, not black).
// Time: hal host clock.
#include <stdio.h>
#include <string.h>
#include <unity.h>
#ifndef ASSETS_REMOTE
#define ASSETS_REMOTE
#endif
#include "../src/emulation/arena.cpp"
#include "../src/machines/menu/menu.cpp"

static const int COUNT = 10;
// the remote image's 131 games: indices above 127 do not fit int8_t
static const int MANY = 131;


static unsigned int keys;
unsigned int Input::buttons_get(void) { return keys; }

uint8_t hud_glyph_line(char, uint8_t) { return 0; }
// machineBase::reset(), never called
extern "C" void ResetZ80(Z80 *) {}

static const FlashAsset<uint8_t, COMPRESSED> blob = { };
static const Logo logos[COUNT] = { {blob}, {blob}, {blob}, {blob}, {blob},
                                   {blob}, {blob}, {blob}, {blob}, {blob} };

static uint16_t logoColor(int i) { return (uint16_t)((i + 2) << 8); }

void Logo::decodeInto(uint8_t *slot) const {
  uint16_t *palette = (uint16_t *)slot;
  for(uint32_t c = 0; c < COLORS; c++) {
    palette[c] = logoColor(this - logos);
  }
  memset(slot + COLORS * sizeof(uint16_t), 0, PIXELS / 2);
}

template<int I> static const Logo &logo() { return logos[I]; }
static const Logo &(*const logoFns[COUNT])() = { logo<0>, logo<1>, logo<2>, logo<3>, logo<4>,
                                                 logo<5>, logo<6>, logo<7>, logo<8>, logo<9> };

// uncached[i]: remote game i not downloaded yet
static bool uncached[MANY];
static BundleRef refs[MANY];
bool Loader::available(const BundleRef *ref) { return !ref || !uncached[ref - refs]; }

static machineInfo machines[MANY];
static Input input;
static unsigned short frame_buffer[640 * 8];
static sprite_S sprites[128];
static unsigned char memory[RAMSIZE];
static Menu *menu;

static void open(int8_t shown, int8_t preselect, int16_t count = COUNT) {
  for(int i = 0; i < count; i++) {
    machines[i] = machineInfo();
    machines[i].logo = logoFns[i % COUNT];
    machines[i].bundle = &refs[i];
  }
  delete menu;
  menu = new Menu(machines, count, shown, preselect);
  menu->init(&input, frame_buffer, sprites, memory);
  keys = 0;
}

void setUp(void) {
  static bool arena = false;
  if(!arena) {
    Arena::init();
    arena = true;
  }
  memset(uncached, 0, sizeof(uncached));
  hal::host::setMicros(1000000);
}

void tearDown(void) {
  delete menu;
  menu = nullptr;
}

#endif // MENU_HOST_H
