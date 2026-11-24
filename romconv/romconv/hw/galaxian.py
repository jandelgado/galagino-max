"""Tile/sprite decode and palette for Galaxian-family hardware (2bpp tile planes,
Frogger-style 16x16 sprite layout)."""
from collections.abc import Sequence

from romconv.gfx import resnet
from romconv.gfx.color import rgb565_swapped
from romconv.gfx.sprites import parse_sprite_galaxian, sprite_row_values
from romconv.gfx.tiles import dump_chr_values, parse_chr_2


# MAME galaxian_palette: 1k/470/220 ohm red and green, 470/220 ohm blue, 470 ohm
# pulldown, scaled to RGB_MAXIMUM 224 (headroom for stars and shells)
_RGB_MAXIMUM = 224
_RG = ((1000, 470, 220), 470, 0)
_WEIGHTS, _ = resnet.resistor_weights(0, _RGB_MAXIMUM, -1.0, [_RG, _RG, ((470, 220), 470, 0)])


def palette(prom: Sequence[int]) -> list[int]:
    """Byte-swapped RGB565 of each color PROM byte (bits 0-2 red, 3-5 green, 6-7 blue)."""
    out = []
    for v in prom:
        r = resnet.combine(_WEIGHTS[0], v & 1, (v >> 1) & 1, (v >> 2) & 1)
        g = resnet.combine(_WEIGHTS[1], (v >> 3) & 1, (v >> 4) & 1, (v >> 5) & 1)
        b = resnet.combine(_WEIGHTS[2], (v >> 6) & 1, (v >> 7) & 1)
        out.append(rgb565_swapped(r, g, b))
    return out


def convert_tiles(plane0: Sequence[int], plane1: Sequence[int]) -> list[list[int]]:
    tiles = []
    for t in range(len(plane0) // 8):
        tiles.append(dump_chr_values(parse_chr_2(plane0[t * 8:t * 8 + 8], plane1[t * 8:t * 8 + 8])))
    return tiles


def convert_sprites(plane0: Sequence[int], plane1: Sequence[int]) -> list[list[int]]:
    """Unflipped sprites, 16 row values each. The blitters flip at draw time."""
    sprites = []
    for s in range(len(plane0) // 32):
        sprites.append(sprite_row_values(parse_sprite_galaxian(plane0[32 * s:32 * (s + 1)],
                                                               plane1[32 * s:32 * (s + 1)])))
    return sprites
