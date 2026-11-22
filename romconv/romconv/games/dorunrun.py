"""Do! Run Run (Universal 1984, MAME universal/docastle.cpp, set 1 `dorunrun`).

docastle board with the dorunrun address maps. Main ROM at CPU 0000-1fff and
4000-9fff, stored without the gap: CPU 4000 is offset 0x2000. CPU3 PROM
(bprom2.bin) is not used. ROT0: gfx stored unrotated (hw.docastle).
"""
from romconv.core.context import Context
from romconv.core.job import Job
from romconv.hw.docastle import convert_game

_MAIN = (("2764.p1", "9fe44911e0aa8d4c7299472a31c401e064d63d17"),   # 0000-1fff
         ("2764.l1", "fbee57d68352fd4062aac55cd1070f001714d0a3"),   # 4000-5fff
         ("2764.k1", "095ad2ee1f53be3203830263cb0c9efbe4710c56"),   # 6000-7fff
         ("2764.n1", "12101c351bf800319172c459b5e7c69cb5603806"))   # 8000-9fff
_SLAVE = ("27128.p7", "2434478810c6301197997be76505f5fc6beba5d3")
_TILES = ("27128.a3", "f9b45e6297cbbc4d1ee2df7ac377c5daf5181b0f")
_SPRITES = (("2764.m4", "350423a1e602e23b229095021942d4b14a4736a7"),
            ("2764.l4", "1e235a0f44207c53af2c8da631e5a8e08b231258"),
            ("2764.j4", "e2e3c056f35a22e48115557e10fcd172ad2f91f1"),
            ("2764.h4", "1d4aa0af79a2ed7b935d4ce92d978bf738f08eb3"))
_PROM = ("dorunrun.clr", "7a465fe30b6008793d33f6e07086c89111e1e407")


def _convert(ctx: Context) -> None:
    convert_game(ctx, "dorunrun",
                 main=b"".join(ctx.rom(n, s) for n, s in _MAIN),
                 slave=ctx.rom(*_SLAVE),
                 tiles=ctx.rom(*_TILES),
                 sprites=b"".join(ctx.rom(n, s) for n, s in _SPRITES),
                 prom=ctx.rom(*_PROM), rotated=False)


JOB = Job(name="dorunrun", convert=_convert, machine="dorunrun", zips=("dorunrun.zip",), plan=False)
