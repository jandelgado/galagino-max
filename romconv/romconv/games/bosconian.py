"""Convert MAME set bosco (Bosconian, Namco 1981, version 5; romszip/bosco.zip) and the 50xx
MCU program (romszip/namco50.zip) into galagino headers.

Reference: MAME namco/galaga.cpp (ROM_START( bosco ), gfx_bosco), namco/bosco.cpp (palette,
tilemaps, bullets), namco/starfield_05xx.cpp (stars). ROT0: cells stay in native orientation.
The 54xx program (namco54_rom.h) comes from the namco54 job.
"""
from collections.abc import Sequence

from romconv.core.context import Context
from romconv.core.errors import ConversionError
from romconv.core.job import Job
from romconv.emit.asset import emit_compressed, emit_plain
from romconv.emit.text import hex_block
from romconv.emit.write import banner
from romconv.gfx.cells import emit_cells
from romconv.gfx.color import rgb565_swapped
from romconv.gfx.gfxutil import mame_decode, step
from romconv.gfx.resnet import combine, resistor_weights
from romconv.gfx.rom import rom_bytes_all
from romconv.gfx.wavetable import wavetable

_CPU1 = (("bos5_1.3p", "32d0402fc4882cae2c3655f24087f9f1911f99c1"),
         ("bos5_2.3m", "2633c7518bf0918f33dac8fbed7aa7053a4793f0"),
         ("bos5_3.2m", "6e34837b1d18637b94b3e772ff1b61ffe70e8fcc"),
         ("bos5_4.2l", "dfc5a7ff62a0eabc900b43ef6b8e86e4d46125fe"))
_CPU2 = (("bos5_5.3f", "53a1242490575938fca9e738546c93edf82ad7d3"),
         ("bos5_6.3j", "c99feb051ab62ef3f7278a411938cd09e731fc19"))
_CPU3 = (("bos1_7.2c", "547236adca9174f5cc0ec05b9649618bb92ba630"),)
_CHARS = (("bos1_14.5d", "c5a9d7b1f9b4acda8fb9762414e085cb5fb80c9e"),)
_SPRITES = (("bos1_13.5e", "425614cd0642743a82ef9c1aada29774a92203ea"),)
_DOTS = (("bos1-4.2r", "47af3f67e50794e839b74fe61197af2228084efd"),)
_PALETTE = (("bos1-6.6b", "54c100ec9d173d7dd48a453ebed5f625053cb6e0"),)
_LOOKUP = (("bos1-5.4m", "3542ead6421d169c3569e121ec2be304e108787c"),)
_WSG = "bos1-1.1d"
_VOICE = (("bos1_9.5n", "2b264aaeb6eba70ad91593413dca733990e5467b"),
          ("bos1_10.5m", "9c81d7bec73bc605f7dd9a089171b0f34c4bb09a"),
          ("bos1_11.5k", "266f3fae90d2fe38d109096d352863a52b379899"))
_MCU50 = (("50xx.bin", "f03c79451e73b3a93c1591cdb27fedc9f130508d"),)

# charlayout_2bpp: 8x8, planes {0, 4}, x STEP4(8*8,1), STEP4(0,1), y STEP8(0,8)
_CHAR_XOFFS = step(64, 1, 4) + step(0, 1, 4)
# spritelayout_bosco: 16x16, planes {0, 4}, x from bytes 8, 16, 24, 0; y STEP8(0,8), STEP8(256,8)
_SPRITE_XOFFS = step(64, 1, 4) + step(128, 1, 4) + step(192, 1, 4) + step(0, 1, 4)
_SPRITE_YOFFS = step(0, 8, 8) + step(256, 8, 8)

# dotlayout: 8 shapes 4x4, a byte per pixel, planes {5, 6, 7}; transmask 0xf0
_DOT_SHAPES = 8
DOT_CLEAR = 4  # pens 4-7 (plane 5 set) are transparent

# bosco_palette: lookup nibble 0x0f is the transparent pen of chars (indirect 0x1f) and sprites
_CLEAR_LUT = 0x0f
_RESISTORS = (1000, 470, 220)   # color output resistors, low bit first

# 52xx sample table: end of sample n at (lo[n], hi[n]), lo bytes at 0x00, hi at 0x10
_VOICE_TABLE_HI = 0x10
_VOICE_TABLE_MAX = 15

# 05xx LFSR (starfield_05xx.cpp): seed, hit mask / value, period
_LFSR_SEED = 0x7fff
_LFSR_HIT_MASK, _LFSR_HIT_VALUE = 0xfa14, 0x7800
_LFSR_PERIOD = 65535


def _decode_chars(data: bytes) -> list[list[list[int]]]:
    return mame_decode(data, 8, 8, (0, 4), _CHAR_XOFFS, step(0, 8, 8), 128, len(data) // 16)


def _decode_sprites(data: bytes) -> list[list[list[int]]]:
    return mame_decode(data, 16, 16, (0, 4), _SPRITE_XOFFS, _SPRITE_YOFFS, 512, len(data) // 64)


def _decode_dots(data: bytes) -> list[list[int]]:
    """8 shapes of 16 pens (row major); transparent pixels as DOT_CLEAR."""
    shapes = mame_decode(data, 4, 4, (5, 6, 7), step(0, 8, 4), step(0, 32, 4), 128, _DOT_SHAPES)
    return [[min(p, DOT_CLEAR) for row in s for p in row] for s in shapes]


def palette(prom: Sequence[int]) -> list[int]:
    """32 colors (bosco_palette): red and green 3 bits (1k, 470, 220), blue bits 6-7 (470, 220)."""
    (rw, gw, bw), _ = resistor_weights(0, 255, -1.0, [(_RESISTORS, 0, 0), (_RESISTORS, 0, 0),
                                                      (_RESISTORS[1:], 0, 0)])
    return [rgb565_swapped(combine(rw, c & 1, c >> 1 & 1, c >> 2 & 1),
                           combine(gw, c >> 3 & 1, c >> 4 & 1, c >> 5 & 1),
                           combine(bw, c >> 6 & 1, c >> 7 & 1)) for c in prom[:32]]


def star_colors() -> list[int]:
    """64 star colors, 2 bits per gun (red in bits 0-1); the n/c red and green low bit pulls down."""
    (rw, gw, bw), _ = resistor_weights(0, 255, -1.0, [(_RESISTORS[1:], _RESISTORS[0], 0),
                                                      (_RESISTORS[1:], _RESISTORS[0], 0),
                                                      (_RESISTORS[1:], 0, 0)])
    return [rgb565_swapped(combine(rw, i & 1, i >> 1 & 1), combine(gw, i >> 2 & 1, i >> 3 & 1),
                           combine(bw, i >> 4 & 1, i >> 5 & 1)) for i in range(64)]


def _opaque_masks(lut: Sequence[int]) -> list[int]:
    """Per color: bit p set when pen p is drawn (lookup nibble != 0x0f)."""
    return [sum(1 << p for p in range(4) if (lut[4 * c + p] & 0x0f) != _CLEAR_LUT) for c in range(64)]


def lfsr_next(v: int) -> int:
    bit = (v ^ (v >> 3) ^ (v >> 5) ^ (v >> 10)) & 1
    return (v >> 1) | (bit << 15)


def stars() -> list[tuple[int, int, int]]:
    """(LFSR step from the seed, star set, color) of every 05xx hit, by step."""
    stars = []
    v = _LFSR_SEED
    for k in range(_LFSR_PERIOD):
        if (v & _LFSR_HIT_MASK) == _LFSR_HIT_VALUE:
            star_set = (v >> 10 & 1) << 1 | (v >> 8 & 1)
            color = (v >> 5 & 0x07) | (v << 3 & 0x18) | (v << 2 & 0x20)
            stars.append((k, star_set, ~color & 0x3f))
        v = lfsr_next(v)
    return stars


def _voice_samples(rom: bytes) -> int:
    """Samples in the 52xx table: entries while the ends rise and stay in the ROM."""
    def end(n: int) -> int:
        return rom[n] | rom[_VOICE_TABLE_HI + n] << 8

    n = 0
    while n < _VOICE_TABLE_MAX and end(n) < end(n + 1) <= len(rom):
        n += 1
    if n == 0:
        raise ConversionError("bosco 52xx: empty sample table")
    return n


def _emit_bytes(f, name: str, data: bytes) -> None:
    emit_plain(f, name, "unsigned char", "", len(data), "  " + hex_block(data))


def _convert(ctx: Context) -> None:
    with ctx.header("bosconian_rom.h") as f:
        f.write(banner(__file__))
        _emit_bytes(f, "bosconian_rom_cpu1", rom_bytes_all(ctx, _CPU1))
        _emit_bytes(f, "bosconian_rom_cpu2", rom_bytes_all(ctx, _CPU2))
        _emit_bytes(f, "bosconian_rom_cpu3", rom_bytes_all(ctx, _CPU3))
        _emit_bytes(f, "bosconian_50xx", rom_bytes_all(ctx, _MCU50))

    budget = 0
    with ctx.header("bosconian_gfx.h") as f:
        f.write(banner(__file__))
        budget += emit_cells(f, "bosconian_tiles", _decode_chars(rom_bytes_all(ctx, _CHARS)), 2)
        budget += emit_cells(f, "bosconian_sprites", _decode_sprites(rom_bytes_all(ctx, _SPRITES)), 2)
        dots = [p for shape in _decode_dots(rom_bytes_all(ctx, _DOTS)) for p in shape]
        emit_compressed(f, "bosconian_dots", "unsigned char", "[16]", _DOT_SHAPES, dots)
        budget += len(dots)

    # colors: chars use palette 16-31, sprites 0-15, bullets 31-28, stars their own 64
    pal = palette(rom_bytes_all(ctx, _PALETTE))
    lut = rom_bytes_all(ctx, _LOOKUP)
    with ctx.header("bosconian_cmap.h") as f:
        f.write(banner(__file__))
        emit_compressed(f, "bosconian_cmap_tiles", "unsigned short", "[4]", 64,
                        [pal[0x10 | (lut[i] & 0x0f)] for i in range(256)])
        emit_compressed(f, "bosconian_cmap_sprites", "unsigned short", "[4]", 64,
                        [pal[lut[i] & 0x0f] for i in range(256)])
        emit_compressed(f, "bosconian_opaque_tiles", "unsigned short", "", 64, _opaque_masks(lut))
        emit_compressed(f, "bosconian_bullet_colors", "unsigned short", "", 4, [pal[31 - i] for i in range(4)])
        emit_compressed(f, "bosconian_star_colors", "unsigned short", "", 64, star_colors())
        budget += 2 * (256 + 256 + 64 + 4 + 64)

    star_list = stars()
    with ctx.header("bosconian_stars.h") as f:
        f.write(banner(__file__))
        print("// 05xx stars: LFSR step from the seed (bits 0-15), set (16-17), color (18-23)", file=f)
        emit_compressed(f, "bosconian_stars", "uint32_t", "", len(star_list),
                        [k | s << 16 | c << 18 for k, s, c in star_list])
        budget += 4 * len(star_list)

    wavetable(ctx, "bosconian_wavetable", [_WSG], "bosconian_wavetable.h")

    voice = rom_bytes_all(ctx, _VOICE)
    ctx.log.info(f"52xx: {_voice_samples(voice)} samples")
    with ctx.header("bosconian_voice.h", plan=False) as f:
        f.write(banner(__file__))
        # PLAIN: streamed by the audio core, one byte per two nibbles
        _emit_bytes(f, "bosconian_voice", voice)

    rom_total = sum(len(rom_bytes_all(ctx, r)) for r in (_CPU1, _CPU2, _CPU3, _MCU50))
    ctx.log.info(f"resident assets: {budget + rom_total} bytes (limit 182000)")


JOB = Job(name="bosconian", convert=_convert, machine="bosconian", zips=("bosco.zip", "namco50.zip"),
          deps=("namco54",), plan=True)
