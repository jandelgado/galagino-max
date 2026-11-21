#include "../../catalog.h"
#ifdef GAME_ESB

#include "esb.h"
#include "esb_dipswitches.h"
#include "esb_rom.h"
#include "esb_srom.h"
#include "esb_vrom.h"

// main CPU ROM windows
enum : uint16_t {
  BANK1 = 0x6000,      // 0x6000-0x7fff
  WINDOW = 0x8000,     // 0x8000-0x9fff slapstic
  BANK2 = 0xa000,      // 0xa000-0xffff
  PAGE = 0x2000,
};
static const uint8_t WINDOW_NONE = 0xff;

// 1 KB window pages the slapstic reacts to (MAME slapstic101 masks):
// 0x8000 reset and direct / commit addresses 0x8080-0x80b0, 0x9400 bitwise
// 0x954x / 0x955x, 0x9c00 alt start 0x9exx. While idle only the first.
static const uint16_t WATCHED[] = {0x8000, 0x9400, 0x9c00};
static const uint8_t WATCHED_IDLE = 1, WATCHED_ACTIVE = 3;
static const uint8_t WINDOW_ACTIVE = 4; // window key: bank | WINDOW_ACTIVE

// Loops that spin until an IRQ handler changes a RAM flag (Star Wars
// shapes, starwars_board.h IdleLoops; addresses as in PELLETINO's port):
//   main  0xa331 LDA <$46;BMI  until 0x4846 bit 7 clear, bank2 entry 0
//   sound 0xfd42 the Star Wars sound idle loop, same code

esb::esb()
  : esb_bank1_0(esb_bank1_0_blob), esb_bank1_1(esb_bank1_1_blob),
    esb_slap_0(esb_slap_0_blob), esb_slap_1(esb_slap_1_blob),
    esb_slap_2(esb_slap_2_blob), esb_slap_3(esb_slap_3_blob),
    esb_bank2_0_0(esb_bank2_0_0_blob), esb_bank2_0_1(esb_bank2_0_1_blob),
    esb_bank2_0_2(esb_bank2_0_2_blob), esb_bank2_1_0(esb_bank2_1_0_blob),
    esb_bank2_1_1(esb_bank2_1_1_blob), esb_bank2_1_2(esb_bank2_1_2_blob),
    esb_srom_lo(esb_srom_lo_blob), esb_srom_hi(esb_srom_hi_blob),
    esb_vrom(esb_vrom_blob), esb_mproms(esb_mproms_blob) {
  bank1[0] = esb_bank1_0.data();
  bank1[1] = esb_bank1_1.data();
  slap[0] = esb_slap_0.data();
  slap[1] = esb_slap_1.data();
  slap[2] = esb_slap_2.data();
  slap[3] = esb_slap_3.data();
  bank2[0][0] = esb_bank2_0_0.data();
  bank2[0][1] = esb_bank2_0_1.data();
  bank2[0][2] = esb_bank2_0_2.data();
  bank2[1][0] = esb_bank2_1_0.data();
  bank2[1][1] = esb_bank2_1_1.data();
  bank2[1][2] = esb_bank2_1_2.data();
  attach({esb_vrom.data(), esb_srom_lo.data(), esb_srom_hi.data(), esb_mproms.data(), ESB_DSW0,
          ESB_DSW1,
          {0, 0xa331, 0, 0x46, true, 0xfd42}}); // idle loops, see above
}

// the slapstic state is part of the map: set before the board maps
void esb::reset() {
  slapstic.reset();
  window = followed = WINDOW_NONE;
  starwarsBoard::reset();
}

void esb::map_main_rom(bool bank) {
  MemMap &m = main_map();
  m.mapRead(BANK1, WINDOW - 1, bank1[bank]);
  for (uint8_t p = 0; p < PAGES2; p++) {
    const uint16_t a = BANK2 + p * PAGE;
    m.mapRead(a, a + PAGE - 1, bank2[bank][p]);
  }
  follow_slapstic();
}

// After a slapstic access: map the window but the pages the slapstic
// watches in its state; map off while it watches all.
void GAME_IRAM esb::follow_slapstic() {
  const uint8_t key = slapstic.key();
  if (key == followed) {
    return;
  }
  followed = key;

  const bool idle = slapstic.idle();
  const uint8_t w = slapstic.bank() | (idle ? 0 : WINDOW_ACTIVE);
  if (w != window) {
    window = w;
    MemMap &m = main_map();
    m.mapRead(WINDOW, BANK2 - 1, slap[slapstic.bank()]);
    const uint8_t watched = idle ? WATCHED_IDLE : WATCHED_ACTIVE;
    for (uint8_t i = 0; i < watched; i++) {
      m.unmap(WATCHED[i], WATCHED[i] + MemMap::PAGE_BYTES - 1);
    }
  }
  main_cpu.map = slapstic.watchesAll() ? &m6809_no_map : main_map().pages();

  // The alt sequence (0x9063: LDA 0,X at 0x9dfe) counts the 6809's dummy
  // reads of 0x9e00 and 0xffff. The idle slapstic only reacts to 0x8000,
  // which no dummy read hits (0x7ff0-0x7fff holds data, no code): skip
  // their cost then.
  main_cpu.dummy_reads = !slapstic.idle();
}

// main CPU access the map did not serve: the window, I/O, and everything
// while the map is off
uint8_t GAME_IRAM esb::read_main(uint16_t a) {
  if ((a & ~(PAGE - 1)) == WINDOW) {
    return slap[slapstic.bank()][a - WINDOW];
  }
  const uint8_t *page = main_map().readPage(a);
  return page ? page[MemMap::offset(a)] : main_read(a);
}

// the slapstic sees each access after it happened (MAME read tap)
unsigned char GAME_IRAM esb::m6809_read(m6809_state *s, uint16_t addr) {
  if (s != &main_cpu) {
    return starwarsBoard::m6809_read(s, addr);
  }
  const uint8_t v = read_main(addr);
  slapstic.access(addr);
  follow_slapstic();
  return v;
}

void GAME_IRAM esb::m6809_write(m6809_state *s, uint16_t addr, uint8_t val) {
  if (s != &main_cpu) {
    starwarsBoard::m6809_write(s, addr, val);
    return;
  }
  uint8_t *page = main_map().writePage(addr);
  if (page) {
    page[MemMap::offset(addr)] = val;
  } else {
    main_write(addr, val);
  }
  slapstic.access(addr);
  follow_slapstic();
}

unsigned char GAME_IRAM esb::m6809_read_opcode(m6809_state *s, uint16_t addr) {
  return m6809_read(s, addr);
}

#ifdef LED_PIN
// logo colors (logos/esb.png): yellow letters, dark yellow, red frame
static constexpr CRGB ESB_LED_YELLOW(0xfcbb15), ESB_LED_ORANGE(0xb1840f), ESB_LED_RED(0x882d0f);
static const uint8_t LED_MIDDLE = NUM_LEDS / 2;

const CRGB esb::MENU_LEDS[NUM_LEDS] = {
    ESB_LED_RED, ESB_LED_ORANGE, ESB_LED_YELLOW, ESB_LED_YELLOW,
    ESB_LED_YELLOW, ESB_LED_ORANGE, ESB_LED_RED};

// the cabinet trigger lamp lights the middle LED white
void esb::gameLeds(CRGB *leds) {
  ledShow(leds, MENU_LEDS);
  if (trigger_lamp()) {
    leds[LED_MIDDLE] = CRGB::White;
  }
}
#endif

#endif // GAME_ESB
