#include "../../catalog.h"
#ifdef GAME_FANTASY

#include "fantasy.h"
#include "fantasy_rom.h"
#include "fantasy_gfx.h"
#include "fantasy_proms.h"
#include "fantasy_sound_rom.h"
#include "fantasy_samples.h"

fantasy::fantasy()
  : fantasyBoard(FANTASY_DSW, fantasy_proms),
    fantasy_tiles(fantasy_tiles_blob),
    fantasy_rom(fantasy_rom_blob),
    fantasy_samples(fantasy_samples_blob),
    fantasy_sound_rom(fantasy_sound_rom_blob) {
  rom_ptr = fantasy_rom.data();
  bg_tiles = fantasy_tiles.data();
  sound_rom_ptr = fantasy_sound_rom.data();
  sound_rom_size = fantasy_sound_rom.size();
}

static_assert(FANTASY_SAMPLE_COUNT == 12, "Unexpected Fantasy sample count");

const signed char *fantasy::sample(uint8_t index) {
  if(index < 2 || index - 2 >= FANTASY_SAMPLE_COUNT) return nullptr;
  index -= 2;
  return (const signed char *)(fantasy_samples.data() + fantasy_sample_offsets[index]);
}

uint32_t fantasy::sampleLength(uint8_t index) {
  return index >= 2 && index - 2 < FANTASY_SAMPLE_COUNT ? fantasy_sample_lengths[index - 2] : 0;
}

uint8_t fantasy::sampleDivider(uint8_t index) {
  return index >= 2 && index - 2 < FANTASY_SAMPLE_COUNT ? 4 : 1;
}

void fantasy::reset() {
  fantasyBoard::reset();
  speech_cmd = speech_data_bytes = 0;
  speech_addr = 0;
}

void fantasy::speechWrite(uint8_t v) {
  if((v&0x30)!=0x30) return;
  static const unsigned long table[12]={
    0x04000,0x04297,0x044b6,0x04682,0x04927,0x04be0,
    0x04cc2,0x04e36,0x05000,0x05163,0x052c9,0x053fd
  };
  unsigned char data=v&0x0f;
  if(speech_cmd==2){
    speech_addr|=((unsigned long)data)<<(speech_data_bytes++*4);
    if(speech_data_bytes==5)speech_cmd=0;
  }else if(speech_cmd==4 || speech_cmd==6 || speech_cmd==8){
    speech_cmd=0;
  }else if(data==2){
    speech_cmd=2;speech_addr=0;speech_data_bytes=0;
  }else if(data==4 || data==6 || data==8){
    speech_cmd=data;
  }else if(data==12 && speech_data_bytes==5){
    for(unsigned char i=0;i<12;i++) if(table[i]==speech_addr){soundregs[3]=i;soundregs[4]++;break;}
  }else if(data==10){
    soundregs[3]=0xff;soundregs[4]++;
  }
}

#endif // GAME_FANTASY
