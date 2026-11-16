"""Centipede / Millipede gfx (MAME atari/centiped.cpp): one 2bpp planar ROM pair, LSB plane
0x000-0x7ff, MSB plane 0x800-0xfff. Tiles are 8x8, sprites 8 wide and 16 tall (native); both
emitted as cells turned to the ROT270 panel (sprites 16 wide, 8 tall there)."""
from collections.abc import Sequence

from romconv.core.context import Context
from romconv.emit.write import banner
from romconv.gfx.cells import emit_cells
from romconv.gfx.gfxutil import rot_ccw

_PLANE = 0x800
_SPRITES = 128


def _element(gfx: Sequence[int], first_row: int, rows: int) -> list[list[int]]:
    """rows x 8 native pixels from gfx row first_row on, MSB plane = pen bit 1."""
    return [[((gfx[_PLANE + first_row + y] >> (7 - x)) & 1) << 1 | ((gfx[first_row + y] >> (7 - x)) & 1)
             for x in range(8)] for y in range(rows)]


def write_gfx(ctx: Context, game: str, gfx: Sequence[int], tile_codes: Sequence[int]) -> int:
    """`<game>_gfx.h`: `<game>_tiles` (gfx codes tile_codes, in order) and `<game>_sprites` (all
    128). Returns their size in bytes."""
    tiles = [rot_ccw(_element(gfx, 8 * code, 8)) for code in tile_codes]
    sprites = [rot_ccw(_element(gfx, 16 * code, 16)) for code in range(_SPRITES)]
    with ctx.header(f"{game}_gfx.h") as f:
        f.write(banner(__file__))
        size = emit_cells(f, f"{game}_tiles", tiles, 2)
        size += emit_cells(f, f"{game}_sprites", sprites, 2)
    ctx.log.info(f"  wrote {game}_gfx.h")
    return size
