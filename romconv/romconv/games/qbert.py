# Q*bert (Gottlieb 1982), MAME gottlieb/gottlieb.cpp, sets qbert and sqbert.
# The 8088 program runs on the i8086 core; the main ROM image is emitted whole.
# Tiles: 8x8 4bpp (gfx_8x8x4_packed_msb), 256 codes, one uint32_t per native
#   x column, nibble k = pixel at native y k (ROT270: native x = panel line).
# Sprites: 16x16 4bpp (spr_layout, qb-fg3 = plane 0 = MSB), 256 codes, two
#   words per native x column (y 0-7, y 8-15), same nibble order.
# Palette: RAM, 4 bits per gun through a 2000/1000/470/240 ohm network
#   (180 ohm pulldown); qbert_levels maps a 4-bit gun value to 0..255.
from collections.abc import Callable
from types import MappingProxyType
from typing import NamedTuple

from romconv.core.context import Context
from romconv.core.job import Job
from romconv.emit.asset import emit_compressed
from romconv.emit.write import write_asset
from romconv.gfx.gfxutil import column_words, mame_decode, pack_pens
from romconv.gfx.resnet import combine, resistor_weights
from romconv.plan.budget import log_sizes

_TILE_COUNT = 256
_SPRITE_COUNT = 256
_SPR_PLANES = tuple(n * 0x2000 * 8 for n in range(4))

_SOUND = (("qb-snd1.bin", "8b7d03fbf2ebaa71b3a7e2f636a0d1bb9b796e43"),  # 0x7000
          ("qb-snd2.bin", "09d8053e7e99679b602dcda230d64db7fe6cb7f5"))  # 0x7800
# Votrax SC-01-A speech ROM (MAME votrsc01a)
_SC01 = ("sc01a.bin", "1d6da90b1807a01b5e186ef08476119a862b5e6d")


class _Set(NamedTuple):
    main: tuple   # 8088 0xa000, 0xc000, 0xe000
    bg: tuple
    fg: tuple     # qb-fg3 (plane 0) first


# Faster, Harder, More Challenging Q*bert (sqbert, Mylstar 1983 prototype): the
# qbert board and sound ROMs, own main and graphics ROMs.
_SETS = MappingProxyType({
    "qbert": _Set(
        main=(("qb-rom2.bin", "4cfc5d52dd6c82163e035af82d6112c0c93a3797"),
              ("qb-rom1.bin", "ca6acdef1c9e06b33efe1f0a2df2dfb03723cfbe"),
              ("qb-rom0.bin", "7f8f66d1e6a7905e93cce07fc92e8801370b7194")),
        bg=(("qb-bg0.bin", "12aa6df499eb6996ee35f56acac403ff6290f844"),
            ("qb-bg1.bin", "5bb67e333255c0ea679ab4312256a8a71a950db8")),
        fg=(("qb-fg3.bin", "ae16087a6ceec84551b5d7aae4036e0ed432cbb7"),
            ("qb-fg2.bin", "06894a1474c79c1274efbd32d7371179e7e0a661"),
            ("qb-fg1.bin", "f7f26b879aa8b964ff6311136ed8157e44de736c"),
            ("qb-fg0.bin", "807d16459838f129e10b913890bbc95065d5dd40"))),
    "sqbert": _Set(
        main=(("qb-rom2.bin", "d4402c5d16c0aa55efbceb83f0b30082b8434df7"),
              ("qb-rom1.bin", "749a87b3c40ba0a2ecd2ca962786e066daf63e30"),
              ("qb-rom0.bin", "e2028a453aa34aaffa2c465f64a963504315df3c")),
        bg=(("qb-bg0.bin", "2c320eb8aae8841046ac3fca3bdaeeba778360e4"),
            ("qb-bg1.bin", "dc1897f939c8d837627ff6e06609afe305566a3b")),
        fg=(("qb-fg3.bin", "11777d95ba79bd0ec7b964b76c1dc129db857816"),
            ("qb-fg2.bin", "5e77ef46ccd55f79a5fa90521baa7c22e3783fe5"),
            ("qb-fg1.bin", "9ed83017f6c8e44337ad76c68b095f2c3300aadb"),
            ("qb-fg0.bin", "5264598f33aa76455ae4107d0f265c2a372ed67a"))),
})


def _join(read: Callable[[str], bytes], roms) -> bytes:
    return b"".join(read(name) for name, _ in roms)


def main_image(read: Callable[[str], bytes], game: str = "qbert") -> bytes:
    """8088 address space 0xa000-0xffff."""
    return _join(read, _SETS[game].main)


def tile_words(bg: bytes) -> list[int]:
    tiles = mame_decode(bg, 8, 8, [0, 1, 2, 3], [4 * i for i in range(8)], [32 * i for i in range(8)],
                        256, _TILE_COUNT)
    return column_words(tiles, 4)


def decode_sprites(fg: bytes) -> list[list[list[int]]]:
    return mame_decode(fg, 16, 16, _SPR_PLANES, list(range(16)), [16 * i for i in range(16)], 256,
                       _SPRITE_COUNT)


def sprite_words(sprites) -> list[int]:
    return [pack_pens([s[y][x] for y in range(h * 8, h * 8 + 8)], 4)
            for s in sprites for x in range(16) for h in range(2)]


def levels() -> list[int]:
    """gottlieb.cpp video_start: compute_resistor_weights(0, 255, -1, 4 x {2000, 1000, 470, 240}, 180, 0)."""
    (w,), _ = resistor_weights(0, 255, -1.0, [([2000, 1000, 470, 240], 180, 0)])
    return [combine(w, v & 1, (v >> 1) & 1, (v >> 2) & 1, (v >> 3) & 1) for v in range(16)]


def _make_convert(game: str) -> Callable[[Context], None]:
    roms = _SETS[game]

    def convert(ctx: Context) -> None:
        def read(name: str) -> bytes:
            return ctx.rom(name, dict(roms.main + _SOUND + roms.bg + roms.fg)[name])

        main = main_image(read, game)
        sound = _join(read, _SOUND)
        sc01 = bytes(ctx.rom(_SC01[0], _SC01[1], zip="votrax-qbert.zip"))
        tiles = tile_words(_join(read, roms.bg))
        sprites = sprite_words(decode_sprites(_join(read, roms.fg)))

        def write(name, fn):
            write_asset(ctx, name, None, fn)

        def rom(f):
            emit_compressed(f, f"{game}_main_rom", "unsigned char", "", len(main), main)
            emit_compressed(f, f"{game}_sound_rom", "unsigned char", "", len(sound), sound)
            emit_compressed(f, f"{game}_sc01", "unsigned char", "", len(sc01), sc01)

        def gfx(f):
            emit_compressed(f, f"{game}_tiles", "uint32_t", "[8]", _TILE_COUNT, tiles)
            emit_compressed(f, f"{game}_sprites", "uint32_t", "[32]", _SPRITE_COUNT, sprites)
            emit_compressed(f, f"{game}_levels", "unsigned char", "", 16, levels())

        write(f"{game}_rom.h", rom)
        write(f"{game}_gfx.h", gfx)
        log_sizes(ctx, {"main": len(main), "sound": len(sound), "sc01": len(sc01), "tiles": _TILE_COUNT * 32,
                        "sprites": _SPRITE_COUNT * 128, "levels": 16})

    return convert


JOB = Job(name="qbert", convert=_make_convert("qbert"), machine="qbert", zips=("qbert.zip", "votrax-qbert.zip"))
SQBERT_JOB = Job(name="sqbert", convert=_make_convert("sqbert"), machine="sqbert",
                 zips=("sqbert.zip", "votrax-qbert.zip"))
