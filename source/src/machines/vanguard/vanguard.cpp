#include "../../catalog.h"
#ifdef GAME_VANGUARD

#include "vanguard.h"
#include "vanguard_rom.h"
#include "vanguard_gfx.h"
#include "vanguard_proms.h"
#include "vanguard_sound_rom.h"
#include "vanguard_samples.h"

vanguard::vanguard()
  : vanguard_tiles(vanguard_tiles_blob),
    vanguard_rom(vanguard_rom_blob),
    vanguard_samples(vanguard_samples_blob),
    vanguard_sound_rom(vanguard_sound_rom_blob),
    sound(*this, Snk6502Sound::VANGUARD) { memset(&m_cpu, 0, sizeof(m_cpu)); }

static_assert(VANGUARD_SAMPLE_COUNT == 18, "Unexpected Vanguard sample count");

static const uint16_t PLANE_SIZE = 0x800; // 2 bitplanes, 256 codes x 8 rows each

uint8_t vanguard::soundRom(uint16_t addr) {
  return sound_rom_ptr[addr & 0x0fff];
}

const signed char *vanguard::sample(uint8_t index) {
  return index < VANGUARD_SAMPLE_COUNT ?
    reinterpret_cast<const signed char *>(vanguard_samples.data() + vanguard_sample_offsets[index]) : nullptr;
}

uint32_t vanguard::sampleLength(uint8_t index) {
  return index < VANGUARD_SAMPLE_COUNT ? vanguard_sample_lengths[index] : 0;
}

uint8_t vanguard::sampleDivider(uint8_t index) {
  return index < VANGUARD_SAMPLE_COUNT ? vanguard_sample_dividers[index] : 1;
}

uint16_t vanguard::pen(unsigned char p) const {
  unsigned char r = 0x21*(p&1) + 0x47*((p>>1)&1) + 0x97*((p>>2)&1);
  unsigned char g = 0x21*((p>>3)&1) + 0x47*((p>>4)&1) + 0x97*((p>>5)&1);
  unsigned char b = 0x52*((p>>6)&1) + 0xad*((p>>7)&1);
  uint16_t rgb = ((r&0xf8)<<8) | ((g&0xfc)<<3) | (b>>3);
  return (rgb>>8) | (rgb<<8);
}

void vanguard::start() {
  work_ram=memory; char_ram=memory+0x1000;
  for (int i=0;i<64;i++) palette[i]=pen(vanguard_proms[i]);
  m_cpu.read=main_read; m_cpu.write=main_write; m_cpu.fetch=nullptr; m_cpu.user=this;
  rom_ptr = vanguard_rom.data();

  if (!fg_tiles) {
    bg_tiles = vanguard_tiles.data();
    fg_tiles = reinterpret_cast<uint16_t (*)[8]>(Arena::alloc<uint16_t>(CHARS * 8));
  }

  // rule D7; last, where the late unpack was: same first-fit Arena order
  sound_rom_ptr = vanguard_sound_rom.data();
  reset();
}

// RAM and ROM in the 6502's map. Char RAM (0x1000) is mapped for reads
// only: its writes go to main_write, which decodes them into fg_tiles.
void vanguard::mapMemory() {
  map.mapRead(0x0000, 0x1fff, memory);
  map.mapWrite(0x0000, 0x0fff, memory);
  map.mapRead(0x4000, 0xbfff, rom_ptr);
  map.mapRead(0xf000, 0xffff, rom_ptr + 0x4000);  // mirror of 0x8000
  m_cpu.map = map.pages();
}

void vanguard::reset() {
  machineBase::reset();
  work_ram=memory; char_ram=memory+0x1000;
  scroll_x=scroll_y=backcolor=flip_screen=0; charbank=1; fire_direction=0; coin_down=false;
  music0_muted=music1_muted=true;
  speech_cmd=speech_data_bytes=0; speech_addr=0;
  if (m_cpu.read) {
    mapMemory();  // before the reset vector is read
    m6502_reset(&m_cpu);
  }

  // char RAM was just cleared
  if (fg_tiles) {
    memset(fg_tiles, 0, CHARS * sizeof(*fg_tiles));
  }
}

void vanguard::char_write(uint16_t offset, uint8_t value) {
  if (char_ram[offset] == value) {
    return;
  }
  char_ram[offset] = value;
  snk6502Video::setRow(fg_tiles[(offset & (PLANE_SIZE - 1)) >> 3], offset & 7, offset / PLANE_SIZE,
                       value);
}

uint8_t vanguard::main_read(m6502_t *cpu, uint16_t a) {
  vanguard *s=static_cast<vanguard*>(cpu->user);
  unsigned char k=s->input->buttons_get();
  if (a==0x3104) {
    unsigned char v=0;
    if(k&BUTTON_DOWN)v|=0x10; if(k&BUTTON_UP)v|=0x20;
    if(k&BUTTON_RIGHT)v|=0x40; if(k&BUTTON_LEFT)v|=0x80;
    // The original cabinet has four directional fire buttons.  Asserting
    // them together makes the game prioritise fire-down, so the single
    // Galagino FIRE button cycles through the four independent lines.
    if(k&BUTTON_FIRE) v|=(1u << s->fire_direction);
    return v;
  }
  if (a==0x3105) return 0;
  if (a==0x3106) return VANGUARD_DSW;
  if (a==0x3107) return ((k&BUTTON_COIN)?2:0)|((s->music0_muted)?0x10:0)|((k&BUTTON_START)?0x80:0);
  return 0xff;
}

void vanguard::main_write(m6502_t *cpu, uint16_t a, uint8_t v) {
  vanguard *s=static_cast<vanguard*>(cpu->user);
  if(a>=0x1000&&a<0x2000){s->char_write(a-0x1000,v);return;}
  if(a>=0x3100&&a<=0x3102){
    s->soundregs[a-0x3100]=v;
    s->soundregs[5+(a-0x3100)]++; // preserve write strobes for the asynchronous audio task
    if(a==0x3100){
      if(v&0x08)s->music0_muted=true;
      if(v&0x10){
        // The original unmute_channel() restarts the 256-byte tune only when
        // the channel was muted. Repeated unmute writes must not rewind it.
        bool restart=s->music0_muted;
        s->music0_muted=false;
        if(restart)s->soundregs[8]++;
      }
    }else if(a==0x3101){
      // Channel 1 uses bit 3 as a level. Preserve an unmute event even if a
      // later mute write arrives before the asynchronous audio task runs.
      if(v&0x08){
        if(s->music1_muted)s->soundregs[9]++;
        s->music1_muted=false;
      }else s->music1_muted=true;
    }
    return;
  }
  if(a==0x3103){s->backcolor=v&7;s->charbank=(~v>>3)&1;s->flip_screen=v&0x80;return;}
  if(a==0x3200){s->scroll_x=v;return;} if(a==0x3300){s->scroll_y=v;return;}
  if(a==0x3400 && (v&0x30)==0x30) {
    static const unsigned long speech_table[16] = {
      0x04000,0x04325,0x044a2,0x045b7,0x046ee,0x04838,0x04984,0x04b01,
      0x04c38,0x04de6,0x04f43,0x05048,0x05160,0x05289,0x0539e,0x054ce
    };
    unsigned char data=v&0x0f;
    if(s->speech_cmd==2) { // HD38880 ADSET: five address nibbles, least significant first
      s->speech_addr|=((unsigned long)data)<<(s->speech_data_bytes++*4);
      if(s->speech_data_bytes==5)s->speech_cmd=0;
    } else if(s->speech_cmd==4 || s->speech_cmd==6 || s->speech_cmd==8) {
      s->speech_cmd=0; // INT1, INT2 and SYSPD each consume one parameter nibble
    } else if(data==2) {
      s->speech_cmd=2;s->speech_addr=0;s->speech_data_bytes=0;
    } else if(data==4 || data==6 || data==8) {
      s->speech_cmd=data;
    } else if(data==12 && s->speech_data_bytes==5) { // START
      for(unsigned char i=0;i<16;i++)if(speech_table[i]==s->speech_addr){
        s->soundregs[3]=i;s->soundregs[4]++;break;
      }
    } else if(data==10) { // STOP
      s->soundregs[3]=0xff;s->soundregs[4]++;
    }
    return;
  }
}

void vanguard::run_frame() {
  unsigned char k=input->buttons_get(); bool coin=(k&BUTTON_COIN)!=0;
  if(input->fire_raw()) fire_direction=(fire_direction+1)&3;
  else fire_direction=0;
  if(coin&&!coin_down)m_cpu.nmi=1; coin_down=coin;
  m6502_exec(&m_cpu,23520); // 11.289 MHz / 8 / 60 Hz

  vblank.publish([this](VideoState &v) {
    memcpy(v.tile_ram, memory + TILE_RAM_OFFSET, TILE_RAM_SIZE);
    v.scroll_x = scroll_x;
    v.scroll_y = scroll_y;
    v.backcolor = backcolor;
    v.flip_screen = flip_screen;
  });

  m_cpu.irq=1; m6502_exec(&m_cpu,8); m_cpu.irq=0;
  if(!game_started)game_started=1;
}

void vanguard::prepare_frame() {
  vblank.read(video);
}

void vanguard::render_row(short row) {
  const unsigned char *fg = video.tile_ram;
  const snk6502Video::Screen screen = {bg_tiles, fg_tiles, fg, fg + 0x400, fg + 0x800, palette,
                                       video.scroll_x, video.scroll_y, video.backcolor,
                                       video.flip_screen != 0};
  snk6502Video::draw(frame_buffer, row, screen);
}

#endif // GAME_VANGUARD
