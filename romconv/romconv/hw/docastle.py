"""Universal Mr. Do's Castle board (MAME universal/docastle.cpp): gfx and palette.

Tiles 8x8 and sprites 16x16, 4bpp packed msb. Each element is stored as uint32 words
of 8 pens, pen 0 of a word in the low nibble. ROT270 games (docastle) store elements
rotated for the panel: row r = native column W-1-r, nibble c = native row c. ROT0
games (dorunrun) keep native rows: row r = native row r, nibble c = native column c.
"""
from collections.abc import Sequence

from romconv.core.context import Context
from romconv.emit.asset import emit_compressed
from romconv.gfx.color import rgb565_swapped
from romconv.plan.budget import check_budget


def _decode(data: Sequence[int], size: int, *, rotated: bool) -> list[list[int]]:
    """One size x size element (MAME gfx_*x4_packed_msb) as rows of pens."""
    out = [[0] * size for _ in range(size)]
    for y in range(size):
        for x in range(size):
            b = data[y * size // 2 + x // 2]
            pen = (b >> 4) if x % 2 == 0 else (b & 0x0f)
            if rotated:
                out[size - 1 - x][y] = pen
            else:
                out[y][x] = pen
    return out


def _pack_rows(rows: Sequence[Sequence[int]]) -> list[int]:
    """Each row as uint32 words of 8 pens, column 0 in the low nibble."""
    words = []
    for row in rows:
        for i in range(0, len(row), 8):
            words.append(sum(p << (4 * c) for c, p in enumerate(row[i:i + 8])))
    return words


def decode_elements(data: bytes, size: int, *, rotated: bool) -> list[int]:
    """All elements of a gfx ROM region as packed words, element after element."""
    step = size * size // 2
    words = []
    for i in range(0, len(data), step):
        words.extend(_pack_rows(_decode(data[i:i + step], size, rotated=rotated)))
    return words


def palette(prom: Sequence[int]) -> list[int]:
    """MAME 0.289 docastle palette: R bits 5-7, G bits 2-4, B bits 0-1."""
    def level(b0: int, b1: int, b2: int) -> int:
        return 0x23 * b0 + 0x4b * b1 + 0x91 * b2

    def bit(v: int, n: int) -> int:
        return (v >> n) & 1

    return [rgb565_swapped(level(bit(v, 5), bit(v, 6), bit(v, 7)),
                           level(bit(v, 2), bit(v, 3), bit(v, 4)),
                           0x52 * bit(v, 0) + 0xad * bit(v, 1)) for v in prom]


def _write_palette(f, name: str, values: Sequence[int]) -> None:
    """256 entry RGB565 palette as a static C table."""
    f.write(f"static const uint16_t {name}[256] = {{\n")
    for i in range(0, 256, 8):
        f.write("  " + ", ".join(f"0x{v:04x}" for v in values[i:i + 8]) + ",\n")
    f.write("};\n")


def convert_game(ctx: Context, game: str, main: bytes, slave: bytes, tiles: bytes, sprites: bytes,
                 prom: bytes, *, rotated: bool) -> None:
    """Headers <game>_main_rom/slave_rom/tiles/sprites (compressed) and <game>_palette."""
    tile_words = decode_elements(tiles, 8, rotated=rotated)
    sprite_words = decode_elements(sprites, 16, rotated=rotated)

    with ctx.header(f"{game}_main_rom.h") as f:
        emit_compressed(f, f"{game}_main_rom", "unsigned char", "", len(main), list(main))
    with ctx.header(f"{game}_slave_rom.h") as f:
        emit_compressed(f, f"{game}_slave_rom", "unsigned char", "", len(slave), list(slave))
    with ctx.header(f"{game}_tiles.h") as f:
        emit_compressed(f, f"{game}_tiles", "uint32_t", "[8]", len(tile_words) // 8, tile_words)
    with ctx.header(f"{game}_sprites.h") as f:
        emit_compressed(f, f"{game}_sprites", "uint32_t", "[16][2]", len(sprite_words) // 32,
                        sprite_words)
    with ctx.header(f"{game}_palette.h") as f:
        _write_palette(f, f"{game}_palette", palette(prom[:256]))

    resident = len(main) + len(slave) + 4 * (len(tile_words) + len(sprite_words))
    check_budget(ctx, resident)
