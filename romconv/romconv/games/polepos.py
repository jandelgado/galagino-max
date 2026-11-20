# Pole Position (Namco 1982), MAME namco/polepos.cpp ROM_START( polepos ), files of
# romszip/polepos.zip. Z80 + two Z8002; the 54xx program comes from the namco54 job.
#
# Z8002 ROMs: ROM_LOAD16_BYTE pairs, the even file holds the high byte of each word (the
# Z8002 is big endian). Emitted as words as the CPU reads them; the machine maps them
# little-endian in its page table. Each region is 0x8000 bytes with ROMREGION_ERASE00: only
# the 0x4000 bytes of ROM are emitted, the machine maps 0x4000-0x7fff to zeros.
#
# Video (MAME namco/polepos_v.cpp): alpha and background chars as 2bpp cells, sprites
# 16x16 / 32x32 as 4bpp cells (the big sprite region ends in zeros, trimmed: the machine
# draws a missing code as pen 0), road and scaling ROMs as bytes, and the colour PROMs
# folded into RGB565 lookups per layer and 128V half (polepos_palette).
#
# convert() serves both sets of the board (Pole Position II: games/polepos2.py),
# symbols and headers prefixed with the game name.
from dataclasses import dataclass

from romconv.core.context import Context
from romconv.core.job import Job
from romconv.emit.asset import emit_compressed, emit_plain
from romconv.emit.text import hex_block
from romconv.gfx.cells import emit_cells
from romconv.gfx.color import rgb565_swapped
from romconv.gfx.gfxutil import mame_decode, step
from romconv.gfx.wavetable import wavetable

_SPRITE_PENS = 16
_CLEAR = 15                      # lookup nibble of a transparent pen (alpha, sprites)
_ALPHA_BASE = (0x20, 0x60)       # palette base per 128V half
_SPRITE_BASE = (0x10, 0x50)
_ROAD_BASE = 0x40


def _words(hi: bytes, lo: bytes) -> list[int]:
    """Big-endian words from the even (high byte) and odd (low byte) ROM files."""
    return [h << 8 | l for h, l in zip(hi, lo)]


def _level(nibble: int) -> int:
    """Gun level of a palette PROM nibble: 2.2k, 1k, 470, 220 ohm."""
    weights = (0x0e, 0x1f, 0x43, 0x8f)
    return sum(w for b, w in enumerate(weights) if nibble >> b & 1)


def _chars(data: bytes) -> list[list[list[int]]]:
    """charlayout_2bpp: planes { 0, 4 }, x 0-3 then 64-67."""
    xoffs = step(0, 1, 4) + step(64, 1, 4)
    return mame_decode(data, 8, 8, (0, 4), xoffs, step(0, 8, 8), 128, len(data) // 16)


def _sprites(data: bytes, size: int) -> list[list[list[int]]]:
    """smallspritelayout (16) / bigspritelayout (32): planes { 0, 4, half, half + 4 }, x in
    groups of 4 every 8 bits, a row every 2 * size bits."""
    half = len(data) * 4
    xoffs = [g * 8 + k for g in range(size // 4) for k in range(4)]
    row = 2 * size
    return mame_decode(data, size, size, (0, 4, half, half + 4), xoffs, step(0, row, size), row * size,
                       half // (row * size))


def _trim(tiles: list[list[list[int]]]) -> list[list[list[int]]]:
    """Drops trailing all-zero elements."""
    n = len(tiles)
    while n and not any(any(r) for r in tiles[n - 1]):
        n -= 1
    return tiles[:n]


def _color_tables(proms: bytes) -> dict[str, list[int]]:
    """MAME polepos_palette folded into RGB565 per layer. alpha [half][64 colors x 4 pens],
    background [64 x 4], sprite [half][64 x 16], road [16 x 64], opaque: pen masks of the 64
    alpha then the 64 sprite colours, vpos: the 12 bit vertical position modifiers."""
    p = [v & 0x0f for v in proms]
    palette = [rgb565_swapped(_level(p[i]), _level(p[0x100 + i]), _level(p[0x200 + i])) for i in range(128)]

    def lookup(base: int, n: int, bases: tuple[int, ...]) -> list[int]:
        return [palette[b + p[base + i]] for b in bases for i in range(n)]   # clear pens: never drawn

    def opaque(base: int, colors: int, pens: int) -> list[int]:
        return [sum(1 << k for k in range(pens) if p[base + c * pens + k] != _CLEAR)
                for c in range(colors)]

    return {
        "palette": palette,
        "alpha": lookup(0x300, 256, _ALPHA_BASE),
        "background": [palette[p[0x400 + i]] for i in range(256)],
        "sprite": lookup(0xc00, 1024, _SPRITE_BASE),
        "road": [palette[_ROAD_BASE + p[0x800 + i]] for i in range(1024)],
        "opaque": opaque(0x300, 64, 4) + opaque(0xc00, 64, _SPRITE_PENS),
        "vpos": [p[0x500 + i] | p[0x600 + i] << 4 | p[0x700 + i] << 8 for i in range(256)],
    }


_Rom = tuple[str, str]         # file name, SHA1
_BIG_PAD = None                # gfx4 hole: 0x2000 zeros


@dataclass(frozen=True)
class RomSet:
    """ROM files of one set, in MAME region order."""
    z80: tuple[_Rom, ...]                     # 0000-2fff
    sub1: tuple[tuple[_Rom, _Rom], ...]       # (even = high byte, odd) file pairs
    sub2: tuple[tuple[_Rom, _Rom], ...]
    alpha: _Rom
    background: _Rom
    small: tuple[_Rom, _Rom]                  # planes 0+1, 2+3
    big: tuple[_Rom | None, ...]              # 8 x 0x2000 of gfx4, None: zeros
    proms: tuple[tuple[int, _Rom], ...]       # offset in the 0x1000 PROM region
    engine: tuple[_Rom, ...]
    voice: tuple[_Rom, ...]


_ROAD = (("pp1_30.3a", "9cc26c6d3604c0f60d716f86e67e9d9c0487f87d"),    # road control
         ("pp1_31.2a", "90113ff0c93ed86d95067290088705bb5e6608d1"),    # road bits 1
         ("pp1_32.1a", "f377d053821c74aee93ebcd30a4d43e6156f3cfe"))    # road bits 2
_SCALE = ("pp1_27.1l", "f7a59970831cdaaa7bf59c2221a38e4746c54244")     # vertical sprite scaling
_WAVES = "pp1-5.3b"
# vertical position modifier PROMs, the same in both sets
VPOS_PROMS = ((0x500, ("pp1-15.9a", "682b7dd22e51d5db52c0804b7e27e47641dfa6bd")),
              (0x600, ("pp1-16.10a", "c7030d8b64b80e107c446f6fbdd63f560c0a91c0")),
              (0x700, ("pp1-17.11a", "b8f17758f114f5e247b65b3f2922ca2660757e66")))

_POLEPOS = RomSet(
    z80=(("pp3_9.6h", "88a1d4eefacbcf7d0e59edc0110edf225cad15c4"),
         ("pp1_10b.5h", "460326a6cea201db2df813013c95562a222ea95d")),
    sub1=((("pp3_2.8l", "92424c1042f520af115fb271fc11f4914a346ae2"),
           ("pp3_1.8m", "69f3e2e871f1cdc1efee91688acad4417683474d")),),
    sub2=((("pp3_6.4l", "41745f5b6b0af2cb1ee80843194c070eac9e74e7"),
           ("pp3_5.4m", "d5fd657a9197f1751f6fca430d3ef18d37ed774e")),),
    alpha=("pp3_28.1f", "869a7389a684ccedd14868fb03400b1f8088acca"),
    background=("pp1_29.1e", "af1aa2199fcf73a3afbe760857ff117865350954"),
    small=(("pp3_25.1n", "ea4a58fcc1d829ad0efa13a02f90fadc61e6e0bc"),
           ("pp3_26.1m", "468319469bde6b7dc0cf8244299d8dc927059b2d")),
    big=(("pp1_17.5n", "0938f5f9f5cc6d7c1096c569449db78dbc42da01"),
         ("pp1_19.4n", "8f830549a629b019125e59801e5027e4e4b3c0f2"),
         ("pp1_21.3n", "b56d84e5e5e0ddeb0e71851ba66e5fa1b1409551"), _BIG_PAD,
         ("pp1_18.5m", "b26d505266ccf23bfd867f881756c3251c80f57b"),
         ("pp1_20.4m", "af7be549c5fa47551a8dca4c0a531552147fa50f"),
         ("pp1_22.3m", "1d88a3069e9b15febd2835dd63e5511b3b2a6b45"), _BIG_PAD),
    proms=((0x000, ("pp1-7.8l", "e1f3cb10a03d23f8c1d422acf271dba4e7b98cb1")),
           (0x100, ("pp1-8.9l", "956ac5117c1e310f554ac705aa2dc24a796c36a5")),
           (0x200, ("pp1-9.10l", "d1860105bf91297533ccc4aa6775987df198d0fa")),
           (0x300, ("pp2-10.2h", "e8bf1db5c1fb04a35763099965cf5c588240bde5")),
           (0x400, ("pp1-11.4d", "d330b1e5ebccf5bbefcf71486fd80d816de38196")),
           *VPOS_PROMS,
           (0x800, ("pp1-12.3c", "ba2407f6eff124e881b354f13205a4c058b7cf60")),
           (0xc00, ("pp3-6.6m", "453fbdfd053c2a026cd41b57d0a71754b69a15da"))),
    engine=(("pp1_15.6a", "c07e77a050200d6fe9952031f971ca35f4d15ff8"),
            ("pp1_16.5a", "3818dc94c60cd78c4212ab7a4367cf3d98166ee6")),
    voice=(("pp2_11.2e", "52342572940489175607bbf5b6cfd05ee9b0f004"),
           ("pp2_12.2f", "101d9da28333ca290b0235eefb5ec9b094e1736e"),
           ("pp2_13.1e", "7e94f5b6ee32f6af37df54cfb72d96f9b543f9e2")),
)


def _load(ctx: Context, roms) -> bytes:
    return b"".join(ctx.rom(*r) for r in roms)


def _sub_words(ctx: Context, pairs) -> list[int]:
    return [w for hi, lo in pairs for w in _words(ctx.rom(*hi), ctx.rom(*lo))]


def convert(ctx: Context, game: str, roms: RomSet) -> None:
    """Writes <game>_rom_z80.h, _rom_sub1/2.h, _gfx.h, _road.h, _colors.h, _wavetable.h,
    _sound_roms.h with <game>_ symbols."""
    z80 = _load(ctx, roms.z80)
    with ctx.header(f"{game}_rom_z80.h") as f:
        emit_compressed(f, f"{game}_rom_z80", "unsigned char", "", len(z80), list(z80))
    for name, pairs in (("rom_sub1", roms.sub1), ("rom_sub2", roms.sub2)):
        words = _sub_words(ctx, pairs)
        with ctx.header(f"{game}_{name}.h") as f:
            emit_compressed(f, f"{game}_{name}", "unsigned short", "", len(words), words)

    pad = bytes(0x2000)   # gfx4 is 0x10000: a missing ROM reads zeros
    big = b"".join(pad if r is _BIG_PAD else ctx.rom(*r) for r in roms.big)
    with ctx.header(f"{game}_gfx.h") as f:
        emit_cells(f, f"{game}_alpha_tiles", _chars(ctx.rom(*roms.alpha)), 2)
        emit_cells(f, f"{game}_bg_tiles", _chars(ctx.rom(*roms.background)), 2)
        emit_cells(f, f"{game}_sprites16", _sprites(_load(ctx, roms.small), 16), 4)
        emit_cells(f, f"{game}_sprites32", _trim(_sprites(big, 32)), 4)

    road = _load(ctx, _ROAD)
    scale = ctx.rom(*_SCALE)
    with ctx.header(f"{game}_road.h") as f:
        emit_compressed(f, f"{game}_road", "unsigned char", "", len(road), list(road))
        emit_compressed(f, f"{game}_scale", "unsigned char", "", len(scale), list(scale))

    proms = bytearray(0x1000)
    for ofs, rom in roms.proms:
        data = ctx.rom(*rom)
        proms[ofs:ofs + len(data)] = data
    tables = _color_tables(bytes(proms))
    with ctx.header(f"{game}_colors.h") as f:
        for name, symbol in (("alpha", "alpha_colors"), ("background", "bg_colors"), ("sprite", "sprite_colors"),
                             ("road", "road_colors"), ("opaque", "opaque"), ("vpos", "vpos")):
            values = tables[name]
            emit_compressed(f, f"{game}_{symbol}", "unsigned short", "", len(values), values)

    # sound: WSG waves; engine samples (8 volume slots of 0x800) and 52xx voice samples
    wavetable(ctx, f"{game}_wavetable", [_WAVES], f"{game}_wavetable.h")
    engine = _load(ctx, roms.engine)
    voice = _load(ctx, roms.voice)
    with ctx.header(f"{game}_sound_roms.h") as f:
        emit_plain(f, f"{game}_engine", "unsigned char", "", len(engine), "  " + hex_block(engine))
        emit_plain(f, f"{game}_voice", "unsigned char", "", len(voice), "  " + hex_block(voice))


def _convert(ctx: Context) -> None:
    convert(ctx, "polepos", _POLEPOS)


# namco54_rom.h comes from the namco54 job
JOB = Job(name="polepos", convert=_convert, machine="polepos", zips=("polepos.zip",), deps=("namco54",),
          plan=True)
