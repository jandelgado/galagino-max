#include "../../catalog.h"
#ifdef GAME_POOYAN

#include "pooyan.h"
#include "pooyan_rom.h"
#include "pooyan_snd_rom.h"
#include "pooyan_tilemap.h"
#include "pooyan_spritemap.h"
#include "../../emulation/spriteflip.h"

pooyan::pooyan()
  : pooyan_rom(pooyan_rom_blob),
    pooyan_snd_rom(pooyan_snd_rom_blob),
    pooyan_spritemap(pooyan_spritemap_blob),
    pooyan_tilemap(pooyan_tilemap_blob) { }

// ROMs and RAM through the maps; sprite RAM (256 bytes mirrored inside a
// page) and I/O are left for ioRead / ioWrite
void pooyan::start(void) {
  rom_ptr = pooyan_rom.data();
  snd_rom_ptr = pooyan_snd_rom.data();

  Z80Map &main = maps[0];
  main.mapRead(0x0000, 0x7FFF, rom_ptr);
  main.mapRead(0x8000, 0x83FF, memory + POOYAN_COLORRAM);
  main.mapWrite(0x8000, 0x83FF, memory + POOYAN_COLORRAM);
  mapVideoRam();
  main.mapRead(0x8800, 0x8FFF, memory + POOYAN_WORKRAM);
  main.mapWrite(0x8800, 0x8FFF, memory + POOYAN_WORKRAM);

  // sound: ROM 0x0000-0x1FFF, 1 KB RAM mirrored over 0x3000-0x3FFF
  Z80Map &sound = maps[1];
  sound.mapRead(0x0000, 0x1FFF, snd_rom_ptr);
  for (uint32_t a = 0x3000; a < 0x4000; a += Z80Map::PAGE_BYTES) {
    sound.mapRead(a, a + Z80Map::PAGE_BYTES - 1, snd_ram);
    sound.mapWrite(a, a + Z80Map::PAGE_BYTES - 1, snd_ram);
  }

  selectCpu(0, maps[0]);
}

// Video RAM writes detect the boot: mapped once the game has started.
void pooyan::mapVideoRam() {
  maps[0].unmap(0x8400, 0x87FF);
  maps[0].mapRead(0x8400, 0x87FF, memory + POOYAN_VIDEORAM);
  if (game_started) {
    maps[0].mapWrite(0x8400, 0x87FF, memory + POOYAN_VIDEORAM);
  }
}

unsigned char pooyan::ioRead(unsigned short Addr) {
  if(current_cpu == 1) {
    // ---- Sound CPU memory map (MAME: timeplt_sound_map) ----
    // ROM 0x0000-0x2FFF (only 0x0000-0x1FFF has data, the rest reads 0xFF)
    // AY#1 data read (0x4000, mirrored 0x4000-0x4FFF)
    if((Addr & 0xF000) == 0x4000) {
      unsigned char reg = ay_addr[0] & 0x0F;
      if(reg == 14) return soundlatch;         // Port A = soundlatch
      if(reg == 15) {
        // Port B = timer: LS90 bi-quinary counter, divide-by-5120
        // MAME: timeplt_timer[(total_cycles / 512) % 10]
        // 2560 snd_icnt/frame, /44 = 58.2 tick/frame (target MAME 58.3)
        static const unsigned char timeplt_timer[10] = {
          0x00, 0x10, 0x20, 0x30, 0x40, 0x90, 0xa0, 0xb0, 0xa0, 0xd0
        };
        return timeplt_timer[(snd_icnt / 44) % 10];
      }
      return ay_regs[0][reg];
    }

    // AY#2 data read (0x6000, mirrored 0x6000-0x6FFF)
    if((Addr & 0xF000) == 0x6000) {
      unsigned char reg = ay_addr[1] & 0x0F;
      return ay_regs[1][reg];
    }

    return 0xFF;
  }

  // ---- Main CPU memory map ----
  // Sprite RAM bank 0: 0x9000-0x90FF, mirror 0x0B00
  if((Addr & 0xF400) == 0x9000)
    return memory[POOYAN_SPRITES0 + (Addr & 0xFF)];

  // Sprite RAM bank 1: 0x9400-0x94FF, mirror 0x0B00
  if((Addr & 0xF400) == 0x9400)
    return memory[POOYAN_SPRITES1 + (Addr & 0xFF)];

  // I/O reads (0xA000+, con mirror MAME)
  // IN0/IN1/IN2/DSW0: base 0xA080/0xA0A0/0xA0C0/0xA0E0, mirror 0x5E1F
  if((Addr & 0xA1E0) == 0xA080) {
    // IN0: coins, start (active-LOW: 0xFF = idle, clear bit = pressed)
    unsigned char keymask = input->buttons_get();
    unsigned char retval = 0xFF;
    if(keymask & BUTTON_COIN)   retval &= ~0x01;  // coin 1
    if(keymask & BUTTON_START)  retval &= ~0x08;  // start 1
    return retval;
  }

  if((Addr & 0xA1E0) == 0xA0A0) {
    // IN1: P1 controls (2-way verticale + fire, active-LOW)
    unsigned char keymask = input->buttons_get();
    unsigned char retval = 0xFF;
    if(keymask & BUTTON_UP)     retval &= ~0x04;
    if(keymask & BUTTON_DOWN)   retval &= ~0x08;
    if(keymask & BUTTON_FIRE)   retval &= ~0x10;
    return retval;
  }

  if((Addr & 0xA1E0) == 0xA0C0) {
    // IN2: P2 (active-LOW, idle)
    return 0xFF;
  }

  if((Addr & 0xA1E0) == 0xA0E0)
    return POOYAN_DSW0;

  // DSW1: base 0xA000, mirror 0x5E7F
  if((Addr & 0xA180) == 0xA000)
    return POOYAN_DSW1 | (input->demoSoundsOff() ? POOYAN_DSW1_DEMO_SOUND_OFF : POOYAN_DSW1_DEMO_SOUND_ON);

  return 0x00;
}

void pooyan::ioWrite(unsigned short Addr, unsigned char Value) {
  if(current_cpu == 1) {
    // ---- Sound CPU writes (MAME: timeplt_sound_map) ----
    // AY#1 data write (0x4000-0x4FFF mirrored)
    if((Addr & 0xF000) == 0x4000) {
      unsigned char reg = ay_addr[0] & 0x0F;
      ay_regs[0][reg] = Value;
      if(reg < 14) soundregs[reg] = Value;  // copy to audio engine
      return;
    }

    // AY#1 address write (0x5000-0x5FFF mirrored)
    if((Addr & 0xF000) == 0x5000) {
      ay_addr[0] = Value & 0x0F;
      return;
    }

    // AY#2 data write (0x6000-0x6FFF mirrored)
    if((Addr & 0xF000) == 0x6000) {
      unsigned char reg = ay_addr[1] & 0x0F;
      ay_regs[1][reg] = Value;
      if(reg < 14) soundregs[16 + reg] = Value;  // copy to audio engine
      return;
    }

    // AY#2 address write (0x7000-0x7FFF mirrored)
    if((Addr & 0xF000) == 0x7000) {
      ay_addr[1] = Value & 0x0F;
      return;
    }

    // Filter control writes 0x8000-0xFFFF (ignore, no RC filters in galagino)
    return;
  }

  // ---- Main CPU writes ----
  if(Addr < 0x8000)
    return;  // ROM

  // Video RAM 0x8400-0x87FF: the first write marks the boot, then mapped
  if(Addr >= 0x8400 && Addr <= 0x87FF) {
    memory[POOYAN_VIDEORAM + (Addr & 0x03FF)] = Value;
    game_started = 1;
    mapVideoRam();
    return;
  }

  // Sprite RAM bank 0: 0x9000-0x90FF, mirror 0x0B00
  if((Addr & 0xF400) == 0x9000) {
    memory[POOYAN_SPRITES0 + (Addr & 0xFF)] = Value;
    return;
  }

  // Sprite RAM bank 1: 0x9400-0x94FF, mirror 0x0B00
  if((Addr & 0xF400) == 0x9400) {
    memory[POOYAN_SPRITES1 + (Addr & 0xFF)] = Value;
    return;
  }

  // LS259 latch 0xA180-0xA187 (mirror 0x5E78): un output per indirizzo, data bit 0
  if((Addr & 0xA180) == 0xA180) {
    unsigned char bit_sel = Addr & 0x07;
    unsigned char bit_val = Value & 1;
    switch(bit_sel) {
      case 0: nmi_enable = bit_val; break;           // Q0 = NMI (irq) enable
      case 1:                                        // Q1 = sound CPU IRQ trigger
        // MAME: edge-triggered (0→1 only), not level-triggered
        if(bit_val && !snd_irq_last) snd_irq_pending = 1;
        snd_irq_last = bit_val;
        break;
      case 2: break;                                 // Q2 = mute audio (ignore)
      case 3: break;                                 // Q3 = coin counter 1
      case 4: break;                                 // Q4 = coin counter 2
      case 5: break;                                 // Q5 = PAY OUT (not used)
      case 6: break;                                 // Q6 = unused
      case 7: flip_screen = !bit_val; break;         // Q7 = flip screen (inverted, ignored: upright)
    }
    return;
  }

  // Sound latch 0xA100 (mirror 0x5E7F)
  if((Addr & 0xA180) == 0xA100) {
    soundlatch = Value;
    return;
  }

  // Watchdog 0xA000 (mirror 0x5E7F)
  if((Addr & 0xA180) == 0xA000)
    return;
}

// Pooyan: Main Z80 @ 3.072 MHz + Sound Z80 @ 1.789 MHz + 2x AY-3-8910
// Stessi clock di Time Pilot: 1280 x (4 step main + 2 step sound) per frame
void pooyan::run_frame(void) {
  for(int i = 0; i < 1280; i++) {
    selectCpu(0, maps[0]);
    StepZ80(&cpu[0]); StepZ80(&cpu[0]); StepZ80(&cpu[0]); StepZ80(&cpu[0]);

    selectCpu(1, maps[1]);
    StepZ80(&cpu[1]); snd_icnt++;
    StepZ80(&cpu[1]); snd_icnt++;

    // "latch" IRQ: only deliver when sound CPU has interrupts enabled (EI)
    // Same pattern as Frogger — prevents lost IRQs during DI periods
    if(snd_irq_pending && (cpu[1].IFF & IFF_1)) {
      IntZ80(&cpu[1], INT_RST38);
      snd_irq_pending = 0;
    }
  }

  // Main CPU: NMI at VBlank
  if(nmi_enable) {
    selectCpu(0, maps[0]);
    IntZ80(&cpu[0], INT_NMI);
  }
}

// Sprites are cells turned to the ROT90 panel by romconv.
// MAME disegna offs ASCENDING (0x10..0x3E): l'ultimo estratto finisce sopra,
// stesso ordine della lista sprite (blit in ordine crescente di s).
void pooyan::prepare_frame(void) {
  active_sprites = 0;

  const unsigned char *bank0 = &memory[POOYAN_SPRITES0];
  const unsigned char *bank1 = &memory[POOYAN_SPRITES1];

  for(int offs = 0x10; offs <= 0x3E && active_sprites < 128; offs += 2) {
    struct sprite_S spr;

    unsigned char sx_raw = bank0[offs];           // landscape X position
    unsigned char sy_raw = bank1[offs + 1];       // landscape Y position
    unsigned char code   = bank0[offs + 1] & 0x3F;  // 64 sprite
    unsigned char attr   = bank1[offs];             // color + flip

    unsigned char color = attr & 0x0F;          // 4-bit color group
    unsigned char flipx = (~attr >> 6) & 1;     // bit6 inverted = flipX
    unsigned char flipy = (attr >> 7) & 1;      // bit7 = flipY

    // MAME: sy = 240 - spriteram2[offs+1]  (timeplt: 241 - raw)
    int sy = 240 - sy_raw;

    // Skip offscreen sprites
    if(sy <= -16 || sy >= 256) continue;

    // ROT90 (come timeplt, con offset -16 per sy=240-raw): native Y ->
    // panel x, native X -> panel line
    spr.x = (int)sy_raw - 16;
    spr.y = (int)sx_raw + 16;

    spr.code = code;
    spr.color = color;

    // cells turned to the panel: native flipY mirrors panel columns
    spr.flags = (flipy ? FLIP_PIXELS : 0) | (flipx ? FLIP_ROWS : 0);

    if((spr.y > -16) && (spr.y < 304) && (spr.x > -16) && (spr.x < 224)) {
      sprite[active_sprites++] = spr;
    }
  }
}

void pooyan::drawTile(const blit::Strip &strip, char col) {
  const unsigned short addr = tileaddr[strip.top >> 3][col];
  const unsigned char cram_val = memory[POOYAN_COLORRAM + addr];

  // MAME get_bg_tile_info: code = videoram (256 tile, no bank),
  // color = attr & 0x0F, flip = TILE_FLIPYX(attr >> 6); ROT90 swaps the
  // axes: native FLIPX (bit6) mirrors panel rows, FLIPY (bit7) pixels.
  const uint8_t flip = ((cram_val & 0x40) ? FLIP_ROWS : 0) | ((cram_val & 0x80) ? FLIP_PIXELS : 0);
  const blit::Cells<uint32_t> tile = {pooyan_tilemap[memory[POOYAN_VIDEORAM + addr]], 8, 8};
  blit::draw(strip, tile, 8 * col, strip.top, flip, pooyan_char_colormap[cram_val & 0x0F],
             blit::ALL);
}

// Transparency: MAME transpen_mask, a pen is clear if LUT[group*16+pen] == 0
// (mask from the converter, not just pen 0).
void pooyan::drawSprite(const blit::Strip &strip, const sprite_S &s) {
  const blit::Cells<uint32_t> cells = {pooyan_spritemap[s.code], 16, 16};
  blit::draw(strip, cells, s.x, s.y, s.flags, pooyan_sprite_colormap[s.color],
             (uint16_t)~pooyan_sprite_transmask[s.color]);
}

void pooyan::render_row(short row) {
  if(row <= 1 || row >= 34) return;

  // MAME render order: tilemap -> sprites (no category, one pass)
  const blit::Strip strip = {frame_buffer, 224, 8 * row};
  for(char col = 0; col < 28; col++)
    drawTile(strip, col);

  for(unsigned char s = 0; s < active_sprites; s++) {
    if((sprite[s].y < 8 * (row + 1)) && ((sprite[s].y + 16) > 8 * row))
      drawSprite(strip, sprite[s]);
  }
}

const Logo &pooyan::logo(void) {
  return pooyan_logo;
}

#ifdef LED_PIN
void pooyan::gameLeds(CRGB *leds) {
  static constexpr LedDotFx DOT = {33, LedPath::BOUNCE, LED_RED, LED_BLACK,
                                   {LED_YELLOW, LED_YELLOW, LED_YELLOW, LED_YELLOW,
                                    LED_YELLOW, LED_YELLOW, LED_YELLOW}};
  ledDot(leds, led_state, DOT);
}

const CRGB pooyan::MENU_LEDS[NUM_LEDS] = {LED_RED, LED_YELLOW, LED_RED, LED_YELLOW, LED_RED, LED_YELLOW, LED_RED};
#endif

#endif // GAME_POOYAN
