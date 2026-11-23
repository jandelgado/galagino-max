from collections.abc import Sequence

from romconv.core.context import Context
from romconv.gfx.cells import emit_cells

_BG_ROMS = ("06_l08t.bin", "07_n08t.bin", "08_r08t.bin")
_BG_TILES = 256
_BG_SIZE = 16
_FG_ROMS = ("03_e08t.bin", "04_h08t.bin", "05_k08t.bin")
_FG_TILES = 512
_FG_SIZE = 8


def _decode_bg_tile(data0: Sequence[int], data1: Sequence[int], data2: Sequence[int]) -> list[list[int]]:
    """16x16 3bpp tile; data0/1/2 are the planes of 06_l08t, 07_n08t, 08_r08t (bm0 = MSB)."""
    matrix = [[0] * _BG_SIZE for _ in range(_BG_SIZE)]

    for y in range(_BG_SIZE):
        row_byte_offset = (y % 8) + (16 if y >= 8 else 0)

        bm0 = (data0[row_byte_offset] << 8) | data0[row_byte_offset + 8]
        bm1 = (data1[row_byte_offset] << 8) | data1[row_byte_offset + 8]
        bm2 = (data2[row_byte_offset] << 8) | data2[row_byte_offset + 8]

        for x in range(_BG_SIZE):
            bit_pos = 15 - x
            bit_from_bm0 = 1 if (bm0 & (1 << bit_pos)) else 0
            bit_from_bm1 = 1 if (bm1 & (1 << bit_pos)) else 0
            bit_from_bm2 = 1 if (bm2 & (1 << bit_pos)) else 0
            matrix[y][x] = (bit_from_bm0 * 4) + (bit_from_bm1 * 2) + bit_from_bm2

    return matrix


def rotate_cw(matrix: Sequence[Sequence[int]]) -> list[list[int]]:
    """ROT90 to the panel: panel row y, pixel x shows source row size - 1 - x, pixel y."""
    last = len(matrix) - 1
    return [[matrix[last - x][y] for x in range(len(matrix))] for y in range(len(matrix[0]))]


def convert_bg_tiles(ctx: Context) -> None:
    plane_bm0, plane_bm1, plane_bm2 = (ctx.rom(name) for name in _BG_ROMS)

    chars = []
    tile_byte_size = (_BG_SIZE * _BG_SIZE) // 8
    for i in range(_BG_TILES):
        base_offset = i * tile_byte_size
        chunk0 = plane_bm0[base_offset:base_offset + tile_byte_size]
        chunk1 = plane_bm1[base_offset:base_offset + tile_byte_size]
        chunk2 = plane_bm2[base_offset:base_offset + tile_byte_size]
        chars.append(_decode_bg_tile(chunk0, chunk1, chunk2))

    with ctx.header("bombjack_bg_tiles.h") as f:
        f.write("// File generato automaticamente per il background di Bomb Jack.\n")
        f.write("// Cells in panel orientation (ROT90).\n")
        emit_cells(f, "bombjack_bg_tiles", [rotate_cw(c) for c in chars], 3)


def _decode_fg_tile(plane_data: Sequence[Sequence[int]], tile_index: int) -> list[list[int]]:
    """8x8 3bpp tile; plane_data = [03_e08t (MSB), 04_h08t, 05_k08t (LSB)]."""
    char_matrix = [[0] * _FG_SIZE for _ in range(_FG_SIZE)]
    offset = tile_index * 8

    chunk0 = plane_data[0][offset:offset + 8]
    chunk1 = plane_data[1][offset:offset + 8]
    chunk2 = plane_data[2][offset:offset + 8]

    for y in range(_FG_SIZE):
        for x in range(_FG_SIZE):
            bit_pos = 7 - x
            bit2 = 4 if (chunk0[y] & (1 << bit_pos)) else 0
            bit1 = 2 if (chunk1[y] & (1 << bit_pos)) else 0
            bit0 = 1 if (chunk2[y] & (1 << bit_pos)) else 0
            char_matrix[y][x] = bit0 + bit1 + bit2

    return char_matrix


def convert_fg_tiles(ctx: Context) -> None:
    plane_data = [ctx.rom(name) for name in _FG_ROMS]

    chars = [rotate_cw(_decode_fg_tile(plane_data, i)) for i in range(_FG_TILES)]

    with ctx.header("bombjack_fg_tiles.h") as f:
        f.write("// File generato automaticamente per Bomb Jack (formato uint32_t).\n")
        f.write("// Cells in panel orientation (ROT90).\n\n")
        emit_cells(f, "bombjack_fg_tiles", chars, 3)
