"""Pandora's Palace (Konami / Interlogic 1984, MAME konami/pandoras.cpp, set `pandoras`).

Tiles: 8x8 4bpp packed, 512 codes; sprites: 16x16 4bpp packed, 192 codes, stored turned by
180 degrees. Both as cells turned to the ROT90 panel: panel row = native x, panel pixel =
native y reversed. Palette: 32 colors and two lookups, as Mega Zone.
"""
from romconv.core.context import Context
from romconv.core.job import Job
from romconv.emit.asset import emit_compressed
from romconv.emit.write import write_asset
from romconv.gfx.cells import emit_cells
from romconv.gfx.color import rgb565_swapped
from romconv.gfx.gfxutil import mame_decode, rot_galagino
from romconv.gfx.resnet import combine, resistor_weights
from romconv.plan.budget import log_sizes

_TILE_COUNT = 512
_SPRITE_COUNT = 192
_SPR_XOFFS = tuple(4 * i for i in reversed(range(16)))
_SPR_YOFFS = tuple(64 * i for i in reversed(range(16)))
_I8039_SIZE = 0x1000  # the i8039 addresses the first half of its ROM

_MAIN = (("pand_j13.cpu", "e68c8d76d1abb69ac72b0e2cd8c1dfc540064ee3"),
         ("pand_j12.cpu", "359c3051e5d7a34d0e49578e4c168fd19c73e202"),
         ("pand_j10.cpu", "91321b53e17e58b674104cb95b1c35ee8fecae22"),
         ("pand_j9.cpu", "a4b096dc455425dd60298acf2203659ef6f8d857"))
_SPRITES = (("pand_j18.cpu", "35a27cd5ecc51a9a1acf01eb8078a1028f03be32"),
            ("pand_j17.cpu", "b0c8f642787bab3cd1d76657e56f07f4f6f9073c"),
            ("pand_j16.cpu", "9dbd08b6ca8a66a61e128d1806888696273de848"))
_TILES = (("pand_a18.cpu", "cca92e6ff90e3006a79a214f1211fd659771de53"),
          ("pand_a19.cpu", "549b7ee6e47325b80186441da11879fb8b1b47be"))


def _rgb565(prom: bytes) -> list[int]:
    """MAME palette(): bits 0-2 red, 3-5 green, 6-7 blue."""
    (rw, gw, bw), _ = resistor_weights(0, 255, -1.0, [([1000, 470, 220], 1000, 0),
                                                       ([1000, 470, 220], 1000, 0),
                                                       ([470, 220], 1000, 0)])
    return [rgb565_swapped(combine(rw, c & 1, (c >> 1) & 1, (c >> 2) & 1),
                           combine(gw, (c >> 3) & 1, (c >> 4) & 1, (c >> 5) & 1),
                           combine(bw, (c >> 6) & 1, (c >> 7) & 1)) for c in prom]


def _convert(ctx: Context) -> None:
    def roms(parts):
        return b"".join(ctx.rom(name, sha1) for name, sha1 in parts)

    programs = {
        "main": roms(_MAIN),
        "sub": ctx.rom("pand_j5.cpu", "d2204953d6b6b34cea851bfc9c2b31426e75f90b"),
        "sound": ctx.rom("pand_6c.snd", "4e6cdee99261764bd2fea5abbd49d800baba0dc5"),
        "i8039": ctx.rom("pand_7e.snd", "3693be69f4b32fb3031bcdee8cac0d46ec8c2804")[:_I8039_SIZE],
    }
    # --- gfx_8x8x4_packed_msb ---
    tiles = mame_decode(roms(_TILES), 8, 8, [0, 1, 2, 3], [4 * i for i in range(8)],
                        [32 * i for i in range(8)], 256, _TILE_COUNT)
    # --- spritelayout ---
    sprites = mame_decode(roms(_SPRITES), 16, 16, [0, 1, 2, 3], _SPR_XOFFS, _SPR_YOFFS, 1024,
                          _SPRITE_COUNT)

    rgb = _rgb565(ctx.rom("pandora.2a", "a8dac604bfdaf4b153b75dbf165de113152b6daa"))
    spr_lut = ctx.rom("pandora.17g", "c6581f2d543e38f1de399774183cf0698e61dab5")
    chr_lut = ctx.rom("pandora.16b", "4072c8d61521b34ce4dbce1d48f546402e9539cd")
    # sprites use colors 0-15, characters 16-31
    lut = [b & 0x0F for b in spr_lut] + [(b & 0x0F) | 0x10 for b in chr_lut]

    for name, data in programs.items():
        write_asset(ctx, f"pandoras_rom_{name}.h", None,
                    lambda f, n=name, d=data: emit_compressed(f, f"pandoras_rom_{n}", "unsigned char", "",
                                                              len(d), list(d)))
    write_asset(ctx, "pandoras_tiles.h", None,
                lambda f: emit_cells(f, "pandoras_tiles", [rot_galagino(t) for t in tiles], 4))
    write_asset(ctx, "pandoras_sprites.h", None,
                lambda f: emit_cells(f, "pandoras_sprites", [rot_galagino(s) for s in sprites], 4))

    def palette(f):
        emit_compressed(f, "pandoras_rgb", "unsigned short", "", len(rgb), rgb)
        emit_compressed(f, "pandoras_lut", "unsigned char", "", len(lut), lut)

    write_asset(ctx, "pandoras_palette.h", None, palette)

    sizes = {name: len(data) for name, data in programs.items()}
    log_sizes(ctx, sizes | {"tiles": _TILE_COUNT * 32, "sprites": _SPRITE_COUNT * 128,
                            "rgb": 2 * len(rgb), "lut": len(lut)})


JOB = Job(name="pandoras", convert=_convert, machine="pandoras", zips=("pandoras.zip",))
