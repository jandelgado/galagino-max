#include "../../catalog.h"
#ifdef GAME_ASTDELUX

#include "astdelux.h"
#include "astdelux_rom.h"
#include "astdelux_vrom.h"
#include "../../emulation/audio_mix.h"

// MAME astdelux_map beyond the board's part
enum : uint16_t {
  POKEY = 0x2c00,       // 0x2c00-0x2c0f
  EAROM_READ = 0x2c40,  // 0x2c40-0x2c7f
  EAROM_WRITE = 0x3200, // 0x3200-0x323f
  EAROM_CONTROL = 0x3a00,
  VROM = 0x4800, // 0x4800-0x57ff, holds 6502 code too
  VROM_SIZE = 0x1000,
  ROM = 0x6000, // 0x6000-0x7fff
};
// zero page: players in the current game, 0 in attract (the NMI at 0x787a
// tests it)
static const uint16_t RAM_PLAYERS = 0x22;

static const unsigned int SHIELD_KEYS = BUTTON_DOWN | BUTTON_B;

static const uint8_t LATCH_RAMSEL = 0x10; // audio latch output 4

// POKEY registers beyond AUDF1..AUDC4 (0-7)
enum : uint8_t { POKEY_AUDCTL = 0x08, POKEY_ALLPOT = 0x08, POKEY_RANDOM = 0x0a, POKEY_SKCTL = 0x0f };
enum : uint8_t { SKCTL_RUN = 0x03, AUDCTL_POLY9 = 0x80 };

// soundregs: the POKEY's registers, then AST_SND_*
static const uint8_t NOISE_REGS = 16;
static_assert(NOISE_REGS >= Pokey::REG_COUNT, "sound registers overlap");

// MAME asteroid_a.cpp, astdelux_discrete: relative thrust gain x filter gain
static const float THRUST_GAIN = 1000.0f * 7.6f;
// Mix as in MAME: one voice at volume 2-4 swings about half as far as a full
// explosion. The game's loudest chord (volumes 4 + 8) stays below AUDIO_MAX;
// only its onset clips, for some ms.
static const int32_t MIX_POKEY = 4;
static const float MIX_NOISE = 0.6f;

// astdelux.lay: grey x (0.533, 1, 1)
static uint16_t tint565(uint16_t grey) {
  const uint16_t c = (grey >> 8) | (grey << 8);
  const uint16_t rgb = ((((c >> 11) * 8 + 7) / 15) << 11) | (c & 0x07ff);
  return (rgb >> 8) | (rgb << 8);
}

// "(C)(P)1980 ATARI INC" at twice its size, centered as before, for the
// small panel (as in asteroids.cpp). A LABS sets position and scale for all
// that follows, marks and text. Patches the unpacked copies in Arena.
static void enlarge_copyright(unsigned char *rom, unsigned char *vrom) {
  static const uint8_t SCALE_1 = 0x10; // LABS scale, zero page 0x01
  // attract, y = 416: 0x6ca7 stores scale 0, passes x / 4 and y / 4 to the
  // LABS routine 0x7a1f, then adds an empty vector: its bytes make room
  static const uint8_t ATTRACT[] = {
      0xa9, SCALE_1,    // lda #scale
      0x85, 0x01,       // sta 0x01
      0xa9, 348 / 4,    // lda #x / 4 (was 448)
      0xa2, 416 / 4,    // ldx #y / 4
      0x20, 0x1f, 0x7a, // jsr 0x7a1f
      0xea, 0xea, 0xea};
  memcpy(rom + 0x6ca7 - ROM, ATTRACT, sizeof(ATTRACT));

  // in a game, y = 128: the marks' own LABS (vector ROM 0x5384) and the
  // text's, which 0x713a builds
  static const uint16_t MARKS_X = 316, TEXT_X = 380; // was 416, 448
  vrom[0x5384 - VROM] = MARKS_X & 0xff;
  vrom[0x5385 - VROM] = SCALE_1 | MARKS_X >> 8;
  rom[0x713b - ROM] = SCALE_1;
  rom[0x713f - ROM] = TEXT_X / 4;
}

astdelux::astdelux()
  : asteroidsBoard({VROM, VROM_SIZE, ROM, RAM_PLAYERS, ASTDELUX_DSW1, NOISE_REGS,
                    SHIELD_KEYS, SHIELD_KEYS}),
    astdelux_rom(astdelux_rom_blob),
    astdelux_vrom(astdelux_vrom_blob),
    earom(0x00), // as MAME: erased cells would show as invalid high scores
    pokey(Pokey::CLOCKS_1512KHZ),
    noise(THRUST_GAIN) {
  if (!native) { // HDMI: at its own size
    enlarge_copyright(const_cast<unsigned char *>(astdelux_rom.data()),
                      const_cast<unsigned char *>(astdelux_vrom.data()));
  }
  attach(astdelux_rom.data(), astdelux_vrom.data());
  for (uint16_t &c : palette) {
    c = tint565(c);
  }
}

void astdelux::reset() {
  asteroidsBoard::reset();
  earom.reset();
  pokey_running = false;
  random_base = 0;
}

// ALLPOT: DIP switches; the game reads it only while the chip runs
uint8_t astdelux::pokey_read(uint8_t reg) const {
  switch (reg) {
    case POKEY_ALLPOT: return ASTDELUX_DSW2;
    case POKEY_RANDOM: {
      const bool poly9 = soundregs[Pokey::REG_AUDCTL] & AUDCTL_POLY9;
      return Pokey::random(pokey_running ? cpu_cycles() - random_base : 0, poly9);
    }
  }
  return 0;
}

// In attract every NMI stops the POKEY for some 25 cycles. Only RANDOM
// follows: the game plays pure tones, which do not depend on the reset, and
// the renderer on the other core would drop a chunk when it saw it.
void astdelux::pokey_write(uint8_t reg, uint8_t v) {
  if (reg <= POKEY_AUDCTL) {
    soundregs[reg] = v;
  } else if (reg == POKEY_SKCTL) {
    const bool run = v & SKCTL_RUN;
    if (run && !pokey_running) {
      random_base = cpu_cycles();
    }
    pokey_running = run;
    if (run) {
      soundregs[Pokey::REG_SKCTL] = v;
    }
  }
}

uint8_t astdelux::gameRead(uint16_t a) {
  if ((a & ~0x0f) == POKEY) {
    return pokey_read(a & 0x0f);
  }
  if ((a & ~(Er2055::SIZE - 1)) == EAROM_READ) {
    return earom.read();
  }
  return 0;
}

void astdelux::gameWrite(uint16_t a, uint8_t v) {
  if ((a & ~0x0f) == POKEY) {
    pokey_write(a & 0x0f, v);
  } else if ((a & ~(Er2055::SIZE - 1)) == EAROM_WRITE) {
    earom.latch(a, v);
  } else if (a == EAROM_CONTROL) {
    earom.control(Er2055::swapC1C2(v));
  }
}

void astdelux::latchWritten(uint8_t latch) {
  setRamsel(latch & LATCH_RAMSEL);
}

void astdelux::renderAudio(int16_t *out, int n) {
  pokey.render(soundregs, out, n);
  for (int i = 0; i < n; i++) {
    const int32_t fx = noise.step(soundregs + NOISE_REGS, 0) * MIX_NOISE;
    out[i] = audioClamp(out[i] * MIX_POKEY + fx, AUDIO_MAX);
  }
}

#ifdef LED_PIN
// logo colors
static constexpr CRGB ASTDELUX_LED_RED(0xff3c01), ASTDELUX_LED_ORANGE(0xffa924),
    ASTDELUX_LED_BLUE(0x1f93c8);

const CRGB astdelux::MENU_LEDS[NUM_LEDS] = {
    ASTDELUX_LED_BLUE, ASTDELUX_LED_RED, ASTDELUX_LED_ORANGE, ASTDELUX_LED_ORANGE,
    ASTDELUX_LED_ORANGE, ASTDELUX_LED_RED, ASTDELUX_LED_BLUE};

void astdelux::gameLeds(CRGB *leds) {
  explosionLeds(leds, MENU_LEDS, ASTDELUX_LED_ORANGE);
}
#endif

#endif // GAME_ASTDELUX
