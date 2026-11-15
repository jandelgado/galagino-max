"""Cells: the one tile and sprite layout blit draws (source/src/emulation/blit.h).

One word = 8 pixels of a row, pixel 0 (leftmost on the panel) in the lowest bits. 2bpp in
`unsigned short`, 3 and 4bpp in `uint32_t` (a nibble per pixel). A w x h element is h rows of
w / 8 words, top row first. Decoders pass `tiles[t][y][x]` pens already in panel orientation.

    16 x 16 at 2bpp:  row 0 = words 0, 1 (pixels 0-7, 8-15), row 1 = words 2, 3, ...
"""
from collections.abc import Sequence
from types import MappingProxyType

from romconv.core.errors import ConversionError
from romconv.core.header import HeaderWriter
from romconv.emit.asset import emit_compressed, emit_plain
from romconv.emit.text import WIDTH, flat_body

_PIXELS = 8
# bits per pixel in a word, word type
_LAYOUT = MappingProxyType({2: (2, "unsigned short"), 3: (4, "uint32_t"), 4: (4, "uint32_t")})

_Tile = Sequence[Sequence[int]]


def cell_words(tile: _Tile, bpp: int) -> list[int]:
    """Words of one element, rows top to bottom."""
    bits, _ = _LAYOUT[bpp]
    words = []
    for row in tile:
        for x0 in range(0, len(row), _PIXELS):
            words.append(sum(pen << (bits * k) for k, pen in enumerate(row[x0:x0 + _PIXELS])))
    return words


def _check(symbol: str, tiles: Sequence[_Tile], bpp: int) -> None:
    if bpp not in _LAYOUT:
        raise ConversionError(f"{symbol}: {bpp} bpp, cells hold 2, 3 or 4")
    h, w = len(tiles[0]), len(tiles[0][0])
    if w % _PIXELS or h % _PIXELS:
        raise ConversionError(f"{symbol}: {w} x {h} is not a multiple of {_PIXELS}")
    for tile in tiles:
        if len(tile) != h or any(len(row) != w for row in tile):
            raise ConversionError(f"{symbol}: elements differ in size")
        if any(pen >> bpp for row in tile for pen in row):
            raise ConversionError(f"{symbol}: pen over {bpp} bpp")


def emit_cells(f: HeaderWriter, symbol: str, tiles: Sequence[_Tile], bpp: int, *, plain: bool = False,
               plan: bool = True) -> int:
    """FlashAsset `<symbol>` of `ctype[h * w / 8]` per element, COMPRESSED or (plain) PLAIN;
    plan as emit_compressed. Returns the size in bytes."""
    _check(symbol, tiles, bpp)
    _, ctype = _LAYOUT[bpp]
    values = [v for tile in tiles for v in cell_words(tile, bpp)]
    dims = f"[{len(values) // len(tiles)}]"
    if plain:
        emit_plain(f, symbol, ctype, dims, len(tiles), flat_body(ctype, values), plan=plan)
    else:
        emit_compressed(f, symbol, ctype, dims, len(tiles), values, plan=plan)
    return len(values) * WIDTH[ctype]
