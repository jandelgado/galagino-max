"""Gfx and palette helpers of the SNK triple Z80 board (MAME snk/snk.cpp;
Ikari Warriors, T.N.K III, HAL21, ASO).

Gfx are stored for galagino's ROT270 strips: one "line" per native x
column, its pixels along native y, 4 bits per pixel, pixel y at nibble
y % 8 of word y / 8.
"""
from romconv.gfx.gfxutil import mame_decode, step


def packed_lsb(data: bytes, size: int) -> list[list[list[int]]]:
    """gfx_<size>x<size>x4_packed_lsb: low nibble = even x."""
    xoffs = [(x // 2) * 8 + (0 if x & 1 else 4) for x in range(size)]
    bits = size * size * 4
    return mame_decode(data, size, size, step(0, 1, 4), xoffs, step(0, size * 4, size), bits, len(data) * 8 // bits)


def sprites_3bpp(data: bytes, size: int) -> list[list[list[int]]]:
    """spritelayout_3bpp / bigspritelayout_3bpp: planes RGN_FRAC(2,3),
    (1,3), (0,3); x STEP8(8n+7,-1) per byte, rows of size bits."""
    plane = len(data) * 8 // 3
    xoffs = [o for n in range(size // 8) for o in step(8 * n + 7, -1, 8)]
    bits = size * size
    return mame_decode(data, size, size, [2 * plane, plane, 0], xoffs, step(0, size, size), bits, plane // bits)


def lines(tile: list[list[int]], bpp: int) -> list[int]:
    """Pack a decoded tile (tile[y][x]) as galagino lines (see module doc)."""
    size = len(tile)
    per_word = min(32 // bpp, size)
    words = []
    for x in range(size):
        for w in range(0, size, per_word):
            words.append(sum(tile[w + i][x] << (bpp * i) for i in range(per_word)))
    return words


# tnk3_palette (snk_v.cpp, T.N.K III, HAL21, ASO): 0x400 entries from 3 PROMs,
# 0x200-0x3ff the shadows (shadow_table[i] = i | 0x200)
_COLORS = 0x400
_SHADOW = 0x200
SPRITE_COLORS = 0x80  # sprite colors 0x000-0x07f
_BG_BASE = 0x080
BG_COLORS = 0x100     # bg colors 0x080-0x17f
_WEIGHTS = (0x0e, 0x1f, 0x43, 0x8f)
# (PROM, bit) per channel bit 0..3
_RED = ((2, 3), (0, 1), (0, 2), (0, 3))
_GREEN = ((2, 2), (1, 2), (1, 3), (0, 0))
_BLUE = ((2, 0), (2, 1), (1, 0), (1, 1))


def _channel(proms: tuple[bytes, bytes, bytes], i: int, bits) -> int:
    return sum(w for w, (p, b) in zip(_WEIGHTS, bits) if (proms[p][i] >> b) & 1)


def palette_rgb(p0: bytes, p1: bytes, p2: bytes) -> list[tuple[int, int, int]]:
    """MAME tnk3_palette: 0..255 channels of all 0x400 entries; p0..p2 are
    color_prom[i], [i + 0x400], [i + 0x800]."""
    proms = (p0, p1, p2)
    return [(_channel(proms, i, _RED), _channel(proms, i, _GREEN), _channel(proms, i, _BLUE))
            for i in range(_COLORS)]


def shadows(pal: list[int]) -> tuple[list[int], list[int]]:
    """Shadow colors of the sprite and bg colors: what pen 6 turns a
    sprite or bg pixel into."""
    sprite = pal[_SHADOW:_SHADOW + SPRITE_COLORS]
    bg = pal[_SHADOW | _BG_BASE:(_SHADOW | _BG_BASE) + BG_COLORS]
    return sprite, bg
