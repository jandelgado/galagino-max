#ifndef MENU_H
#define MENU_H

#include "../../hal/hal.h"
#include "../../emulation/input.h"
#include "../../config.h"
#include "../machineBase.h"
#ifdef MENU_FOCUS
#include <atomic>
#include "logo_zoom.h"
#endif

// Game selection screen, run like any machine: main creates it, asks
// selected() each frame and deletes it to start the chosen game.
// Logos live in Arena while the menu exists.
class Menu : public machineBase {
public:
  static const int16_t NONE = -1;
  static const int16_t MAX_MACHINES = 256;

  // strip starts at shown, then scrolls to the highlighted preselect
  Menu(const machineInfo *machines, int16_t machinesCount, int16_t shown, int16_t preselect);

  void start() override;
  void prepare_frame() override;
  void render_row(short row) override;
#ifdef MENU_FOCUS
  void run_frame() override;
  const int renderWidth() override { return FOCUS_WIDTH; }
  const int renderBuffer() override { return FOCUS_WIDTH * 2 * 8; }
  const int renderRows() override { return hal::VIDEO_NATIVE_H; }
#endif
#ifdef LED_PIN
  void gameLeds(CRGB *leds) override;
#endif

  // chosen machine index, NONE until FIRE/START or menu attract
  int16_t selected() const { return selection; }

private:
#ifdef MENU_FOCUS
  // 6 logos on screen while scrolling (logo_zoom::place()) and the next one
  // on either side, decoded ahead.
  static const unsigned char LOGO_CACHE_SIZE = 8;
  // logos the centred, scrolling strip shows without repeating one
  static const int16_t NO_WRAP_MAX = 5;
  // 2x logo and a margin
  static const int FOCUS_MARGIN = 8;
  static const int FOCUS_WIDTH = 2 * Logo::WIDTH + 2 * FOCUS_MARGIN;
#else
  // Max logos on screen: 3 full + 1 partial while scrolling.
  static const unsigned char LOGO_CACHE_SIZE = 4;
  // up to 3 logos fit the screen
  static const int16_t NO_WRAP_MAX = 3;
#endif

  bool wraps() const { return machinesCount > NO_WRAP_MAX; }
#ifdef MENU_FOCUS
  bool scrolls() const { return true; }
#else
  bool scrolls() const { return wraps(); }
#endif

  void logoColors(const uint8_t *slot, bool active, uint16_t *colors);
  unsigned short convert_RGB565_to_greyscale(unsigned short in);
#ifdef MENU_FOCUS
  void requestLogos();
  int machineAt(int rel) const;
  void render_row_focus(short row);
  void smoothLine(const uint8_t *slot, int y, unsigned short *line, bool last);
#else
  void menu_logo(short row, const uint8_t *slot, char active);
  void refreshLogoCache();
#endif
  const uint8_t *logoBuffer(const Logo &logo);
  void enterMenu();
  void select();
  int scrollTarget(int16_t sel);
  void scroll();
#ifdef MENU_CYLINDER
  void render_row_cylinder(short row);
#endif

  const machineInfo *machines;
  int16_t machinesCount;
  int16_t menu_sel;         // highlighted machine, 1-based
  int16_t selection = NONE;
  unsigned int last_mask;
  uint32_t attract_start;   // menu attract: start menu_sel when idle
  int scroll_offset = 0;

  // Decoded logos (palette + 4 bit pixels, see Logo), allocated from Arena
  // while the menu exists.
  // slot_logo[i] owns logo_pool[i]. Decoding every frame is too slow, so a
  // logo decodes once and stays until scrolled off.
  unsigned char logo_pool_count = 0;
  uint8_t *logo_pool[LOGO_CACHE_SIZE] = { };
  const Logo *slot_logo[LOGO_CACHE_SIZE] = { };
#ifdef MENU_FOCUS
  // The beam does not wait for a decode, so the emulation core decodes:
  //
  //   video core                          emulation core
  //   requestLogos(): slot_logo, LOADING  run_frame(): decode, READY
  //
  // Only the video core assigns slots, never a LOADING one or one that is
  // on screen.
  enum class SlotState : uint8_t { EMPTY, LOADING, READY };
  std::atomic<SlotState> slot_state[LOGO_CACHE_SIZE];

  // Lines of the 2x logo come in pairs, 7 and 8 lie in two strips: line 8
  // waits here. Lives in Arena.
  struct Focus {
    logo_zoom::Smoother smoother;
    uint16_t line[1 + 2 * Logo::WIDTH];  // from element 1
    const uint8_t *slot;                 // logo and line number of `line`
    int y;
  };
  Focus *focus = nullptr;
#endif

#ifdef MENU_CYLINDER
  // per screen line of the drum, built by enterMenu(), lives in Arena
  struct CylinderLine {
    short line;            // line in the 288 line flat menu window, -1 = black
    unsigned char width;   // drawn width in pixels, centred (perspective)
    unsigned char shade;   // brightness, 255 = unshaded
    unsigned char sat;     // colour saturation, 255 = full, 0 = grey
  };
  CylinderLine *cylinder_lut = nullptr;
#endif

#ifdef ASSETS_REMOTE
  // remote games not cached yet: NET marker, menu attract may skip them
  uint32_t net_only[MAX_MACHINES / 32] = { };  // bit per machine
  bool netOnly(int idx) const { return net_only[idx >> 5] & (1u << (idx & 31)); }
  void netStrip(short logo_y, int idx);
  void netLine(unsigned short *line, int logo_line, int logo_height = Logo::HEIGHT);
#if NO_DOWNLOADS_IN_ATTRACT
  int16_t nextAvailable(int16_t sel);
#endif
#endif
};

const char *mchName(uint8_t machineType);
#endif
