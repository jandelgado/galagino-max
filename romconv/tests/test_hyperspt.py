import pytest

from romconv.games import hyperspt

HALF = 0x4000
CHAR_BYTES = 16


@pytest.mark.parametrize("offset, value, x, y, pen", [
    (HALF, 0x08, 0, 0, 8),       # plane 0 of MAME's layout is the MSB
    (HALF, 0x80, 0, 0, 4),
    (0, 0x08, 0, 0, 2),
    (0, 0x80, 0, 0, 1),
    (3, 0x10, 3, 3, 1),
    (8 + 7, 0x10, 7, 7, 1),      # columns 4-7: second 8 bytes
])
def test_tile_layout(offset, value, x, y, pen):
    rom = bytearray(2 * HALF)
    rom[5 * CHAR_BYTES + offset] = value
    tiles = hyperspt._decode_tiles(bytes(rom))
    assert len(tiles) == 1024
    lit = [(t, r, c, p) for t, tile in enumerate(tiles) for r, row in enumerate(tile)
           for c, p in enumerate(row) if p]
    assert lit == [(5, y, x, pen)]
