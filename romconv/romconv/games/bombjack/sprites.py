from collections.abc import Sequence

from romconv.core.context import Context
from romconv.core.errors import ConversionError
from romconv.games.bombjack.tiles import rotate_cw
from romconv.gfx.cells import emit_cells

# MSB, bit 1, LSB planes (the decode order matters)
_ROMS = ("16_m07b.bin", "15_l07b.bin", "14_j07b.bin")
# (width, height, count, symbol)
_SETS = (
    (16, 16, 256, "bombjack_sprites_16x16"),
    (32, 32, 64, "bombjack_sprites_32x32"),
)


def _decode_sprite(rom_planes: Sequence[Sequence[int]], width: int, height: int,
                   base_offset: int) -> list[list[int]]:
    """One sprite, following floooh's GATHER macros."""
    sprite_matrix = [[0] * width for _ in range(height)]
    off = base_offset

    for y in range(height):
        if width == 16:
            bm0 = (rom_planes[2][off] << 8) | rom_planes[2][off + 8]
            bm1 = (rom_planes[1][off] << 8) | rom_planes[1][off + 8]
            bm2 = (rom_planes[0][off] << 8) | rom_planes[0][off + 8]
        elif width == 32:
            bm0 = (rom_planes[2][off] << 24) | (rom_planes[2][off + 8] << 16) | (rom_planes[2][off + 32] << 8) | rom_planes[2][off + 40]
            bm1 = (rom_planes[1][off] << 24) | (rom_planes[1][off + 8] << 16) | (rom_planes[1][off + 32] << 8) | rom_planes[1][off + 40]
            bm2 = (rom_planes[0][off] << 24) | (rom_planes[0][off + 8] << 16) | (rom_planes[0][off + 32] << 8) | rom_planes[0][off + 40]
        else:
            raise ConversionError(f"bombjack sprites: unsupported width {width}")

        for x in range(width):
            bit_pos = width - 1 - x
            sprite_matrix[y][x] = ((((bm2 >> bit_pos) & 1) << 0) |
                                   (((bm1 >> bit_pos) & 1) << 1) |
                                   (((bm0 >> bit_pos) & 1) << 2))

        off += 1
        if width == 16:
            if y == 7:
                off += 8
        elif width == 32:
            if (y & 7) == 7:
                off += 8
            if (y & 15) == 15:
                off += 32

    return sprite_matrix


def convert_sprites(ctx: Context) -> None:
    rom_data = [bytes(ctx.rom(name)) for name in reversed(_ROMS)]

    with ctx.header("bombjack_sprites.h") as f:
        f.write("// File generato automaticamente per gli sprite di Bomb Jack.\n")
        f.write("// Logica di decodifica basata sull'emulatore di floooh.\n")
        f.write("// Cells in panel orientation (ROT90).\n\n")

        for width, height, num_sprites, symbol in _SETS:
            sprite_byte_size = (width * height) // 8
            sprites = [rotate_cw(_decode_sprite(rom_data, width, height, i * sprite_byte_size))
                       for i in range(num_sprites)]
            emit_cells(f, symbol, sprites, 3)
