#include "../../catalog.h"
#if defined(GAME_CENTIPEDE) || defined(GAME_MILLIPEDE)

#include "centipede_board.h"
#include "../../emulation/pokey.h"

// raster timing: IRQ every 32 lines, vblank from line 240, 16 px letterbox
static const int IRQ_STEP = 16;
static const int TOP_BORDER = 16;
static const int SPRITE_CLIP_X = 248; // sprites hidden from native x 248 on

centipedeBoard::centipedeBoard(const Layout &layout, const uint8_t *palette_src)
  : layout(layout), palette_src(palette_src), worm_pal(layout.sprite_pal + 3) {
  memset(&m_cpu, 0, sizeof(m_cpu));
  m_cpu.user = this;
}

void centipedeBoard::resetBoard() {
  frame_cycles = total_cycles = 0;
  in_vblank = false;
  start_lamp = false;
  coin_leds = 0;
  earom.reset();
}

// cycle: target cycle count within the frame
void centipedeBoard::run_until(uint32_t cycle) {
  while (frame_cycles < cycle) {
    frame_cycles += m6502_step(&m_cpu);
  }
}

void centipedeBoard::run_frame() {
  for (int line = 0; line < LINES; line += IRQ_STEP) {
    // MAME generate_interrupt: IRQ clocked on the rising edge of 16V,
    // asserted at lines 48, 112, 176, 240, 256
    if (line & 16) {
      m_cpu.irq = ((line - 1) & 32) ? 1 : 0;
    }

    in_vblank = line >= VBLANK_LINE;
    if (line == VBLANK_LINE) {
      vblank.publish([this](VideoState &v) {
        memcpy(v.ram, memory + layout.video_ram, sizeof(v.ram));
        memcpy(v.palette, palette_src, layout.palette_bytes);
      });
    }

    const int end = line + IRQ_STEP < LINES ? line + IRQ_STEP : LINES;
    run_until((uint32_t)end * CYCLES_PER_FRAME / LINES);
  }
  frame_cycles -= CYCLES_PER_FRAME; // keep the overshoot
  total_cycles += CYCLES_PER_FRAME;
  if (!game_started) {
    game_started = 1;
  }
}

void centipedeBoard::prepare_frame() {
  vblank.read(video);

  for (int i = 0; i < layout.palette_bytes; i++) {
    uint8_t r, g, b;
    layout.rgb(video.palette[i], r, g, b);
    const uint16_t rgb = ((r & 0xf8) << 8) | ((g & 0xfc) << 3) | (b >> 3);
    colors[i] = (rgb >> 8) | (rgb << 8);
  }

  // color byte: bits 7-6 bank (if banked), bits 5-4/3-2/1-0 color of pens
  // 3/2/1, color 0 transparent (MAME init_penmask)
  const uint8_t *sr = video.ram + SPRITE_OFS;
  for (int i = 0; i < 16; i++) {
    const uint8_t b = sr[i], color = sr[0x30 + i];
    Sprite &s = spr[i];
    s.code = ((b & 0x3e) >> 1) | ((b & 1) << 6);
    s.flip = ((b & layout.sprite_flip_rows) ? FLIP_ROWS : FLIP_NONE) |
             ((b & 0x80) ? FLIP_PIXELS : FLIP_NONE);
    s.x = 240 - sr[0x10 + i];
    s.y = 255 - (sr[0x20 + i] + 7) + TOP_BORDER;
    s.opaque = 0;

    const uint16_t *pal = colors + layout.sprite_pal + ((color >> 6) & (layout.banks - 1)) * 4;
    for (int p = 1; p < 4; p++) {
      const uint8_t sel = (color >> (2 * (p - 1))) & 3;
      s.color[p] = pal[sel];
      if (sel) {
        s.opaque |= 1 << p;
      }
    }
  }
}

// the strip shows native tile column tx: 30 tiles along native y
void centipedeBoard::drawTiles(const blit::Strip &strip) {
  const int tx = (255 - (strip.top - TOP_BORDER)) >> 3;
  for (int ty = 0; ty < 30; ty++) {
    const uint8_t d = video.ram[ty * 32 + tx];
    const uint8_t flip = ((d & layout.tile_flip_rows) ? FLIP_ROWS : FLIP_NONE) |
                         ((d & layout.tile_flip_pixels) ? FLIP_PIXELS : FLIP_NONE);
    const uint16_t *pal = colors + layout.tile_pal + ((d >> 6) & (layout.banks - 1)) * 4;
    const blit::Cells<uint16_t> tile = {tiles[d & layout.tile_codes], 8, 8};
    blit::draw(strip, tile, 8 * ty, strip.top, flip, pal, blit::ALL);
  }
}

void centipedeBoard::render_row(short row) {
  const int top = 8 * row - TOP_BORDER; // 256 native columns centered in 288
  if (top < 0 || top >= 256) {
    return;
  }

  const blit::Strip strip(frame_buffer, WIDTH, 8 * row);
  drawTiles(strip);
  if (255 - (top + 7) >= SPRITE_CLIP_X) { // lowest native x of the strip
    return;
  }

  // sprites 0..15, later ones on top
  for (int i = 0; i < 16; i++) {
    const Sprite &s = spr[i];
    const blit::Cells<uint16_t> cells = {sprites[s.code], 16, 8};
    blit::draw(strip, cells, s.x, s.y, s.flip, s.color, s.opaque);
  }
}

#ifdef LED_PIN
static const uint8_t SPR_DEATH = 0x10; // code & 0x3c: 0x10-0x13, 0x50-0x53
static const int SPIDER_RANGE = 64;    // native px, player to spider

// In priority order: coin inserted: white. Player death: red pulse. POKEY
// noise on any chip (explosions): bright flash. START1 lamp off (attract,
// no credit): logo colors, so with a credit they blink along with the
// lamp. Else a two LED worm in the on screen worm's color bouncing across
// the strip, turning red from the edges as the spider closes in on the
// player.
void centipedeBoard::gameLeds(CRGB *leds) {
  if (coin_leds) {
    coin_leds--;
    fill_solid(leds, NUM_LEDS, CRGB::White);
    return;
  }

  const uint8_t *sr = video.ram + SPRITE_OFS;
  int player = -1, spider = -1;
  for (int i = 0; i < 16; i++) {
    const uint8_t code = ((sr[i] & 0x3e) >> 1) | ((sr[i] & 1) << 6);
    if ((code & 0x3c) == SPR_DEATH) {
      fill_solid(leds, NUM_LEDS, (code & 0x40) ? CRGB(0xff, 0, 0) : CRGB(0x40, 0, 0));
      return;
    }
    if (code < layout.segment_end) {
      // body color: pen 3, bank in color byte bits 7-6, color bits 5-4
      const uint8_t c = sr[0x30 + i], sel = (c >> 4) & 3;
      if (sel) {
        worm_pal = layout.sprite_pal + ((c >> 6) & (layout.banks - 1)) * 4 + sel;
      }
    } else if (code == layout.player) {
      player = i;
    } else if ((code & 0x3f) >= layout.spider_first && (code & 0x3f) <= layout.spider_last) {
      spider = i;
    }
  }

  bool noise = false;
  for (int n = 0; n < layout.pokeys; n++) {
    for (int c = 0; c < 4; c++) {
      const uint8_t audc = soundregs[n * Pokey::REG_COUNT + 2 * c + 1];
      noise |= !(audc & 0x20) && (audc & 0x0f);
    }
  }
  if (noise) {
    fill_solid(leds, NUM_LEDS, layout.menu_leds[3]); // the logo's brightest color
    return;
  }

  if (!start_lamp) {
    ledShow(leds, layout.menu_leds);
    return;
  }

  // one step per 4 frames, ping-pong over the strip, body one LED behind
  CRGB color;
  layout.rgb(video.palette[worm_pal], color.r, color.g, color.b);
  fill_solid(leds, NUM_LEDS, CRGB::Black);
  led_frame = (led_frame + 1) % (4 * 2 * (NUM_LEDS - 1));
  const int t = led_frame / 4;
  const int dir = t < NUM_LEDS - 1 ? 1 : -1;
  const int head = dir > 0 ? t : 2 * (NUM_LEDS - 1) - t;
  const int body = head - dir;
  leds[head] = color;
  if (body >= 0 && body < NUM_LEDS) {
    leds[body] = color;
  }

  if (player < 0 || spider < 0) {
    return;
  }
  const int d = abs(sr[0x20 + player] - sr[0x20 + spider]) + abs(sr[0x10 + player] - sr[0x10 + spider]);
  if (d >= SPIDER_RANGE) {
    return;
  }
  const int amount = (SPIDER_RANGE - d) * 255 / SPIDER_RANGE;
  const int half = NUM_LEDS / 2;
  for (int i = 0; i < NUM_LEDS; i++) {
    nblend(leds[i], CRGB::Red, amount * abs(i - half) / half);
  }
}
#endif

#endif // GAME_CENTIPEDE || GAME_MILLIPEDE
