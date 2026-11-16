#include "../../catalog.h"
#if defined(GAME_FANTASY) || defined(GAME_NIBBLER)

#include "fantasy_board.h"
#include "../../emulation/arena.h"

static const uint16_t FG_RAM = 0x400, BG_RAM = 0x800, COLOR_RAM = 0xc00, CHAR_RAM = 0x1000;
static const uint16_t CHAR_PLANE = 0x800; // char RAM: plane of pen bit 1, then bit 0

fantasyBoard::fantasyBoard(uint8_t dsw, const unsigned char *proms)
  : dsw(dsw), proms(proms), sound(*this, Snk6502Sound::FANTASY) {
  memset(&m_cpu, 0, sizeof(m_cpu));
}

uint8_t fantasyBoard::soundRom(uint16_t addr) {
  return addr < sound_rom_size ? sound_rom_ptr[addr] : 0xff;
}

uint16_t fantasyBoard::pen(unsigned char p) {
  const unsigned char r = 0x21 * (p & 1) + 0x47 * ((p >> 1) & 1) + 0x97 * ((p >> 2) & 1);
  const unsigned char g = 0x21 * ((p >> 3) & 1) + 0x47 * ((p >> 4) & 1) + 0x97 * ((p >> 5) & 1);
  const unsigned char b = 0x52 * ((p >> 6) & 1) + 0xad * ((p >> 7) & 1);
  const uint16_t rgb = ((r & 0xf8) << 8) | ((g & 0xfc) << 3) | (b >> 3);
  return (rgb >> 8) | (rgb << 8);
}

void fantasyBoard::start() {
  setRamPointers();
  for (int i = 0; i < 64; i++) {
    palette[i] = pen(proms[i]);
  }
  m_cpu.read = main_read;
  m_cpu.write = main_write;
  m_cpu.fetch = nullptr;
  m_cpu.user = this;

  // start() runs twice
  if (!fg_tiles) {
    fg_tiles = reinterpret_cast<uint16_t (*)[8]>(Arena::alloc<uint16_t>(256 * 8));
  }
  memset((void *)fg_dirty, 1, sizeof(fg_dirty));
  reset();
}

// RAM and ROM in the 6502's map. Char RAM (0x1000) is mapped for reads
// only: its writes go to main_write, which marks the char for decode.
void fantasyBoard::mapMemory() {
  map.mapRead(0x0000, 0x1fff, memory);
  map.mapWrite(0x0000, 0x0fff, memory);
  map.mapRead(0x3000, 0xbfff, rom_ptr);
  map.mapRead(0xf000, 0xffff, rom_ptr + 0x5000);  // mirror of 0x8000
  m_cpu.map = map.pages();
}

void fantasyBoard::setRamPointers() {
  fg_ram = memory + FG_RAM;
  bg_ram = memory + BG_RAM;
  color_ram = memory + COLOR_RAM;
  char_ram = memory + CHAR_RAM;
}

void fantasyBoard::reset() {
  machineBase::reset();
  setRamPointers();
  scroll_x = scroll_y = backcolor = flip_screen = 0;
  charbank = 1;
  coin_down = false;
  music_muted[0] = music_muted[1] = music_muted[2] = true;
  if (m_cpu.read) {
    mapMemory();  // before the reset vector is read
    m6502_reset(&m_cpu);
  }
}

uint8_t fantasyBoard::main_read(m6502_t *cpu, uint16_t a) {
  fantasyBoard *s = static_cast<fantasyBoard *>(cpu->user);
  const unsigned char k = s->input->buttons_get();
  switch (a) {
    case 0x2104: {
      unsigned char v = 0;
      if (k & BUTTON_DOWN) {
        v |= 0x10;
      }
      if (k & BUTTON_UP) {
        v |= 0x20;
      }
      if (k & BUTTON_RIGHT) {
        v |= 0x40;
      }
      if (k & BUTTON_LEFT) {
        v |= 0x80;
      }
      return v;
    }
    case 0x2105: return 0;
    case 0x2106: return s->dsw;
    case 0x2107: return ((k & BUTTON_COIN) ? 2 : 0) | ((k & BUTTON_START) ? 0x80 : 0);
  }
  return 0xff;
}

void fantasyBoard::set_music_level(unsigned char channel, bool enabled) {
  if (!enabled) {
    music_muted[channel] = true;
    return;
  }
  if (music_muted[channel]) {
    soundregs[channel < 2 ? 8 + channel : 11]++;
  }
  music_muted[channel] = false;
}

void fantasyBoard::main_write(m6502_t *cpu, uint16_t a, uint8_t v) {
  fantasyBoard *s = static_cast<fantasyBoard *>(cpu->user);
  if (a >= CHAR_RAM && a < 0x2000) {
    s->memory[a] = v;
    s->fg_dirty[(a >> 3) & 0xff] = 1;
    return;
  }
  if (a >= 0x2100 && a <= 0x2102) {
    const unsigned char port = a - 0x2100;
    s->soundregs[port] = v;
    s->soundregs[5 + port]++;
    if (port == 0) {
      s->set_music_level(0, v & 0x08);
      s->set_music_level(2, v & 0x10);
    } else if (port == 1) {
      s->set_music_level(1, v & 0x08);
    }
    return;
  }
  switch (a) {
    case 0x2103:
      s->soundregs[10] = v;
      s->soundregs[7]++;
      s->backcolor = v & 7;
      s->charbank = (~v >> 3) & 1;
      s->flip_screen = v & 0x80;
      return;
    case 0x2200: s->scroll_x = v; return;
    case 0x2300: s->scroll_y = v; return;
    case 0x2400: s->speechWrite(v); return;
  }
}

void fantasyBoard::run_frame() {
  static const int FRAME_CYCLES = 23520, IRQ_CYCLES = 8;
  const bool coin = input->buttons_get() & BUTTON_COIN;
  if (coin && !coin_down) {
    m_cpu.nmi = 1;
  }
  coin_down = coin;
  m6502_exec(&m_cpu, FRAME_CYCLES);
  m_cpu.irq = 1;
  m6502_exec(&m_cpu, IRQ_CYCLES);
  m_cpu.irq = 0;
  if (!game_started) {
    game_started = 1;
  }
}

// Re-decode RAM chars the CPU wrote since the last frame. Flag cleared
// before the decode: a write during it sets it again for the next frame.
void fantasyBoard::prepare_frame() {
  for(int code = 0; code < 256; code++) {
    if(!fg_dirty[code]) {
      continue;
    }
    fg_dirty[code] = 0;
    for(int y = 0; y < 8; y++) {
      snk6502Video::setRow(fg_tiles[code], y, 1, char_ram[8 * code + y]);
      snk6502Video::setRow(fg_tiles[code], y, 0, char_ram[CHAR_PLANE + 8 * code + y]);
    }
  }
}

void fantasyBoard::render_row(short row) {
  const snk6502Video::Screen screen = {bg_tiles + 256 * charbank, fg_tiles, fg_ram, bg_ram,
                                       color_ram, palette, scroll_x, scroll_y, backcolor,
                                       flip_screen != 0};
  snk6502Video::draw(frame_buffer, row, screen);
}

#endif // GAME_FANTASY || GAME_NIBBLER
