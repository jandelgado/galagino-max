"""Convert MAME set ikarijpb (Ikari Warriors, Korean joystick bootleg;
romszip/ikari.zip, merged set) into galagino headers (MAME snk/snk.cpp,
snk_v.cpp).

Gfx are stored for galagino's ROT270 strips like 1943: one "line" per
native x column, its pixels along native y, 4 bits per pixel, pixel y at
nibble y % 8 of word y / 8:
  tx chars  uint32_t[8]    8x8   (pen 15 transparent)
  bg tiles  uint32_t[32]   16x16
  sp16      uint32_t[32]   16x16 3bpp (pen 7 transparent, 6 shadow)
  sp32      uint32_t[128]  32x32 3bpp (pen 7 transparent, 6 shadow)
"""
from romconv.core.context import Context
from romconv.core.errors import ConversionError
from romconv.core.job import Job
from romconv.emit.asset import emit_compressed, emit_plain
from romconv.emit.text import hex_block
from romconv.emit.write import banner
from romconv.gfx.color import prom_level_4bit, rgb565_swapped
from romconv.gfx.gfxutil import mame_decode, step
from romconv.gfx.rom import rom_bytes_all

# MAME ROM_START( ikarijpb ); files of clones live in <clone>/ of the zip
_CPU_A = (("ikarijpb/ik1.4l", "4b52567fee81018f7a4b33bac79ea521c7d19d52"),
          ("ikarijp/p2.4k", "bfeba5f7019f6eaacf2a5464756d9cb283c5f5a2"))
_CPU_B = (("ikarijp/p3.8l", "70cc30bece54c28205017e755dc32a1c088f9f80"),
          ("ikarijp/p4.8k", "c1b09bffb8d89e607332304b1d8845794f25273f"))
_SOUND = (("ikaria/p5.6e", "19cad05dc9c4495f36e0d8627927ea6d0a971824"),
          ("ikaria/p6.6f", "69866ce41c587721702c92ac2e9ba3f6645004cf"))
_PROMS = (("a6002-1.1k", "8eb62152dcb04f463baf6ec2a66148eb947403ef"),  # red
          ("a6002-2.2l", "62861ef4987003d4965ef5018ccdf7157981d939"),  # green
          ("a6002-3.1l", "faae17398341317e7afbd06b903b8e9e65967bf1"))  # blue
_TX = (("ikarijp/p7.3b", "80e9aadeb626e60318a2139fd1b3875f6256c492"),)
_BG = (("p17.4d", "5a8f14f7a199b5fb1862debda0bceee42cddac59"),
       ("p18.2d", "ffd18074ced8171c9da56c839e8289afc29af2c9"),
       ("ikarijp/p19.4b", "ca25587460491597d462d2526d59afbc9b92fb75"),
       ("p20.2b", "4b212c1dfe4c18eced90ee3a783e7edf8d23c906"))
_SP16 = (("ikarijp/p8.3d", "395c1d22b935c92c50a326edc8b6cd9aab235f7c"),
         ("ikarijp/p9.3f", "1949fc0cef4b30665ad288fa8e506a05741face0"),
         ("ikarijp/p10.3h", "be3c9d44a887ac823039153b832dfae18fe69965"))
_SP32 = (("p11.4m", "4e8ee56a2dbeb9ac2dd74bc584dba29433d91ae0"),
         ("p14.2m", "3e2f0fa00c22f1c0c1427d8d3de57dd9ec7682a9"),
         ("p12.4p", "8ac3d2cd793312434b9ffb8c47c30473f713e0e8"),
         ("p15.2p", "767694c919180de208b6211b593db68fc5a66ff1"),
         ("p13.4r", "1c1c5931e3447c4dcbd54fc8ae383b03cb5fbf5b"),
         ("p16.2r", "124e5328a965ea2af28c4d74934a82394a2ffd72"))

_CPU_BYTES = 0xc000   # each CPU: 16 KB + 32 KB at 0000-bfff
_COLORS = 0x400       # RGB_444_PROMS entries; 0x200-0x3ff are the shadows
_DRAWN = 0x200        # sprites 0x000, bg 0x100, tx 0x180
_BG_BASE = 0x100
_BG_COLORS = 0x80
_SHADOW = 0x200       # shadow_table[i] = i | 0x200


def _packed_lsb(data: bytes, size: int) -> list[list[list[int]]]:
    """gfx_<size>x<size>x4_packed_lsb: low nibble = even x."""
    xoffs = [(x // 2) * 8 + (0 if x & 1 else 4) for x in range(size)]
    bits = size * size * 4
    return mame_decode(data, size, size, step(0, 1, 4), xoffs, step(0, size * 4, size), bits, len(data) * 8 // bits)


def _decode_tx(data: bytes) -> list[list[list[int]]]:
    return _packed_lsb(data, 8)


def _decode_bg(data: bytes) -> list[list[list[int]]]:
    return _packed_lsb(data, 16)


def _sprites_3bpp(data: bytes, size: int) -> list[list[list[int]]]:
    """spritelayout_3bpp / bigspritelayout_3bpp: planes RGN_FRAC(2,3),
    (1,3), (0,3); x STEP8(8n+7,-1) per byte, rows of size bits."""
    plane = len(data) * 8 // 3
    xoffs = [o for n in range(size // 8) for o in step(8 * n + 7, -1, 8)]
    bits = size * size
    return mame_decode(data, size, size, [2 * plane, plane, 0], xoffs, step(0, size, size), bits, plane // bits)


def _decode_sp16(data: bytes) -> list[list[list[int]]]:
    return _sprites_3bpp(data, 16)


def _decode_sp32(data: bytes) -> list[list[list[int]]]:
    return _sprites_3bpp(data, 32)


def _lines(tile: list[list[int]], bpp: int) -> list[int]:
    """Pack a decoded tile (tile[y][x]) as galagino lines (see module doc)."""
    size = len(tile)
    per_word = min(32 // bpp, size)
    words = []
    for x in range(size):
        for w in range(0, size, per_word):
            words.append(sum(tile[w + i][x] << (bpp * i) for i in range(per_word)))
    return words


def _body32(rows: list[list[int]]) -> str:
    return ",\n".join("  {" + ",".join("0x%08x" % v for v in r) + "}" for r in rows)


def _emit_rom(ctx: Context, header: str, name: str, entries) -> None:
    data = rom_bytes_all(ctx, entries)
    if len(data) != _CPU_BYTES:
        raise ConversionError(f"{name}: {len(data)} bytes, expected {_CPU_BYTES}")
    with ctx.header(header) as f:
        f.write(banner(__file__))
        emit_plain(f, name, "unsigned char", "", len(data), "  " + hex_block(data))


def _emit_plain_gfx(ctx: Context, header: str, name: str, words: int, tiles) -> None:
    lines = [_lines(t, 4) for t in tiles]
    with ctx.header(header, plan=False) as f:
        f.write(banner(__file__))
        # PLAIN: larger than an Arena block; read per visible line
        emit_plain(f, name, "uint32_t", f"[{words}]", len(lines), _body32(lines))


def _palette(ctx: Context) -> list[int]:
    # MAME palette_init_rgb_444_proms: resistor weights per bit
    r, g, b = (ctx.rom(*p) for p in _PROMS)
    return [rgb565_swapped(prom_level_4bit(r[i]), prom_level_4bit(g[i]), prom_level_4bit(b[i]))
            for i in range(_COLORS)]


def _convert(ctx: Context) -> None:
    _emit_rom(ctx, "ikari_rom_a.h", "ikari_rom_a", _CPU_A)
    _emit_rom(ctx, "ikari_rom_b.h", "ikari_rom_b", _CPU_B)
    _emit_rom(ctx, "ikari_rom_snd.h", "ikari_rom_snd", _SOUND)

    chars = [_lines(t, 4) for t in _decode_tx(rom_bytes_all(ctx, _TX))]
    with ctx.header("ikari_chars.h") as f:
        f.write(banner(__file__))
        emit_compressed(f, "ikari_chars", "uint32_t", "[8]", len(chars), [w for c in chars for w in c])

    _emit_plain_gfx(ctx, "ikari_bg.h", "ikari_bg", 32, _decode_bg(rom_bytes_all(ctx, _BG)))
    _emit_plain_gfx(ctx, "ikari_sp16.h", "ikari_sp16", 32, _decode_sp16(rom_bytes_all(ctx, _SP16)))
    _emit_plain_gfx(ctx, "ikari_sp32.h", "ikari_sp32", 128, _decode_sp32(rom_bytes_all(ctx, _SP32)))

    # the renderer draws a shadow over a sprite pixel as black
    pal = _palette(ctx)
    if any(pal[_SHADOW | i] != 0 for i in range(_BG_BASE)):
        raise ConversionError("sprite shadow colors are not black")
    with ctx.header("ikari_cmap.h") as f:
        f.write(banner(__file__))
        emit_compressed(f, "ikari_palette", "unsigned short", "", _DRAWN, pal[:_DRAWN])
        shadow = pal[_SHADOW | _BG_BASE:(_SHADOW | _BG_BASE) + _BG_COLORS]
        emit_compressed(f, "ikari_bg_shadow", "unsigned short", "", _BG_COLORS, shadow)


JOB = Job(name="ikari", convert=_convert, machine="ikari", zips=("ikari.zip",), plan=True)
