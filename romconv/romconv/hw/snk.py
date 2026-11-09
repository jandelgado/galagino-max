"""Gfx helpers of the SNK triple Z80 board (MAME snk/snk.cpp; Ikari Warriors,
T.N.K III).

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
