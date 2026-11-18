"""Gfx layouts shared by the Capcom boards 1943 and Gun.Smoke (MAME capcom/1943_v.cpp,
gunsmoke.cpp: identical gfx_layouts, counts follow the ROM size)."""
from romconv.gfx.gfxutil import mame_decode, step


def decode_chars(data):
    """8x8 2bpp, planes {4, 0}, 16 bytes per char."""
    return mame_decode(data, 8, 8, [4, 0], step(0, 1, 4) + step(8, 1, 4), step(0, 16, 8), 128, len(data) // 16)


def decode_tiles(data):
    """32x32 4bpp, planes {half + 4, half, 4, 0}, 256 bytes per tile."""
    half = len(data) * 4
    xoffs = []
    for blk in range(4):
        xoffs += step(blk * 512, 1, 4) + step(blk * 512 + 8, 1, 4)
    return mame_decode(data, 32, 32, [half + 4, half, 4, 0], xoffs, step(0, 16, 32), 2048, len(data) // 512)


def decode_sprites(data):
    """16x16 4bpp, planes {half + 4, half, 4, 0}, 64 bytes per sprite."""
    half = len(data) * 4
    xoffs = step(0, 1, 4) + step(8, 1, 4) + step(256, 1, 4) + step(264, 1, 4)
    return mame_decode(data, 16, 16, [half + 4, half, 4, 0], xoffs, step(0, 16, 16), 512, len(data) // 128)
