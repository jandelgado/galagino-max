from collections.abc import Sequence


def mame_decode(data: Sequence[int], width: int, height: int, planes: Sequence[int], xoffs: Sequence[int],
                yoffs: Sequence[int], bits_per_tile: int, count: int, base_bit: int = 0) -> list[list[list[int]]]:
    """Generic MAME gfx decoder (planes/xoffs/yoffs as absolute OFFSET BIT); tiles[t][y][x]."""
    tiles = []
    for t in range(count):
        base = base_bit + t * bits_per_tile
        tile = []
        for y in range(height):
            row = []
            for x in range(width):
                v = 0
                for p in planes:
                    off = base + yoffs[y] + xoffs[x] + p
                    bit = (data[off >> 3] >> (7 - (off & 7))) & 1
                    v = (v << 1) | bit
                row.append(v)
            tile.append(row)
        tiles.append(tile)
    return tiles


def rot_galagino(tile: Sequence[Sequence[int]]) -> list[list[int]]:
    """90 deg rotation for galagino's portrait framebuffer."""
    n = len(tile)
    return [[tile[n - 1 - x][y] for x in range(n)] for y in range(n)]


def rot_ccw(tile: Sequence[Sequence[int]]) -> list[list[int]]:
    """90 deg counterclockwise: panel row r = native column w - 1 - r, panel pixel c = native
    row c (the ROT270 panel: mikie, rocnrope). A w x h tile turns into h x w."""
    h, w = len(tile), len(tile[0])
    return [[tile[c][w - 1 - r] for c in range(h)] for r in range(w)]


def rot180(tile: Sequence[Sequence[int]]) -> list[list[int]]:
    """Tile turned by 180 degrees: rows and pixels reversed."""
    return [list(row[::-1]) for row in tile[::-1]]


def swap_pen_bits(tile: Sequence[Sequence[int]]) -> list[list[int]]:
    """2bpp tile with pen bits 0 and 1 swapped (pen 1 <-> 2): its planes read in the
    other order."""
    return [[((p & 1) << 1) | (p >> 1) for p in row] for row in tile]


def hex16(v: int) -> str:
    return "0x{:04x}".format(v & 0xFFFF)


def step(start: int, inc: int, n: int) -> list[int]:
    """MAME's STEPn(start, inc) offset list."""
    return [start + i * inc for i in range(n)]


def pack_pens(pens: Sequence[int], bits: int) -> int:
    """Pens into one word, first pen in the lowest `bits`."""
    return sum(p << (bits * i) for i, p in enumerate(pens))


def column_words(tiles: Sequence[Sequence[Sequence[int]]], bits: int) -> list[int]:
    """8x8 tiles[t][y][x] as one word per native x column: the pens of y = 0..7, y = 0 lowest."""
    return [pack_pens([t[y][x] for y in range(8)], bits) for t in tiles for x in range(8)]
