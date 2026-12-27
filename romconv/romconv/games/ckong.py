"""Crazy Kong (Falcon 1981, MAME nichibutsu/cclimber.cpp, set `ckong`).

Crazy Climber board. Tiles and sprites are two decodes of the same four ROMs, in
Galaxian's formats. The game runs with both screen flips on, so MAME's ROT270 picture has
Galaxian's (ROT90) panel orientation too.
"""
from collections.abc import Sequence

from romconv.core.context import Context
from romconv.core.job import Job
from romconv.emit.asset import emit_compressed
from romconv.emit.write import banner
from romconv.gfx.cells import emit_cells
from romconv.gfx.color import prom_rgb_332_resnet, rgb565_swapped
from romconv.gfx.gfxutil import hex16
from romconv.gfx.rom import rom_bytes_all
from romconv.gfx.sprites import parse_sprite_galaxian
from romconv.gfx.tiles import parse_chr_2

_CPU = (("falcon7", "7b18bfe44c32fb64b675bbbe2136344522c79b09"),
        ("falcon8", "4afc494cc264aaa4614da6aed02ce062d9c20850"),
        ("falcon9", "1757428cefad13855a623162101ec01c04006c94"),
        ("falcon10", "75098de72f9b2966534b5c3d4bfaf4893c22150a"),
        ("falcon11", "17b2d3b9e2a82b5278a01cc972cb49705d113127"))
# MAME lists the plane of pen bit 1 first
_GFX_PLANE1 = (("falcon6", "472520aae3837e6026f2a7577d3b2aff371a316c"),
               ("falcon5", "2319a2be04d70989b01f4fc703756ba6e1c1f388"))
_GFX_PLANE0 = (("falcon4", "8c285cbc714d7e6589bd63b3cef7c841ed1c2a4e"),
               ("falcon3", "978b6dbec35f3adc651fddf332db17625099a92e"))
_BIG_PLANE1 = (("falcon2", "d1fbcce1b6242f810e106ff50812636e3168ebc1"),)
_BIG_PLANE0 = (("falcon1", "fef4111f656c58b28e7eac5aa5b5cc7e07ccb2fd"),)
# 16 colors of 4 pens for tiles and sprites, then 8 for the big sprite
_PROMS = (("ck6v.bin", "edce2bc883996c1d72dc6c1c9f62799b162d415a"),
          ("ck6u.bin", "8d98e05cbaa6f55770c12e0a9a8ed9c73cc54423"),
          ("ck6t.bin", "31a5a5ad54417a474d22bb16c473415d99a2b6f1"))
_SAMPLES = (("falcon13", "7f79bf6de117348f606696ed7ea1937bbf926612"),
            ("falcon12", "fd016056aabc23957643f37230f03842294f795e"))

_BPP = 2
_PENS = 1 << _BPP
_TILE_BYTES, _SPRITE_BYTES = 8, 32


def _chunks(data: Sequence[int], size: int) -> list[Sequence[int]]:
    return [data[i:i + size] for i in range(0, len(data), size)]


def _tiles(plane0: Sequence[int], plane1: Sequence[int]) -> list[list[list[int]]]:
    return [parse_chr_2(a, b) for a, b in zip(_chunks(plane0, _TILE_BYTES), _chunks(plane1, _TILE_BYTES))]


def _sprites(plane0: Sequence[int], plane1: Sequence[int]) -> list[list[list[int]]]:
    return [parse_sprite_galaxian(a, b)
            for a, b in zip(_chunks(plane0, _SPRITE_BYTES), _chunks(plane1, _SPRITE_BYTES))]


def _write_bytes(ctx: Context, name: str, header: str, data: bytes) -> int:
    with ctx.header(header) as f:
        f.write(banner(__file__))
        emit_compressed(f, name, "unsigned char", "", len(data), list(data))
    return len(data)


def _write_cells(ctx: Context, name: str, tiles: Sequence[Sequence[Sequence[int]]]) -> int:
    with ctx.header(f"{name}.h") as f:
        f.write(banner(__file__))
        return emit_cells(f, name, tiles, _BPP)


def _write_palette(ctx: Context, prom: bytes) -> None:
    colors = [hex16(rgb565_swapped(*prom_rgb_332_resnet(v))) for v in prom]
    with ctx.header("ckong_cmap.h") as f:
        f.write(banner(__file__))
        f.write("// RGB565, byte swapped: tiles and sprites 0-15, big sprite 16-23\n")
        f.write(f"const unsigned short ckong_colormap[][{_PENS}] = {{\n")
        f.write(",\n".join("  {" + ", ".join(c) + "}" for c in _chunks(colors, _PENS)))
        f.write("\n};\n")


def _convert(ctx: Context) -> None:
    plane0, plane1 = rom_bytes_all(ctx, _GFX_PLANE0), rom_bytes_all(ctx, _GFX_PLANE1)
    big0, big1 = rom_bytes_all(ctx, _BIG_PLANE0), rom_bytes_all(ctx, _BIG_PLANE1)

    arena = _write_bytes(ctx, "ckong_rom", "ckong_rom.h", rom_bytes_all(ctx, _CPU))
    arena += _write_bytes(ctx, "ckong_samples", "ckong_samples_rom.h", rom_bytes_all(ctx, _SAMPLES))
    arena += _write_cells(ctx, "ckong_tiles", _tiles(plane0, plane1))
    arena += _write_cells(ctx, "ckong_sprites", _sprites(plane0, plane1))
    arena += _write_cells(ctx, "ckong_big_tiles", _tiles(big0, big1))
    _write_palette(ctx, rom_bytes_all(ctx, _PROMS))
    ctx.log.info(f"ckong: Arena {arena} bytes")


JOB = Job(name="ckong", convert=_convert, machine="ckong", zips=("ckong.zip",))
