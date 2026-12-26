"""Jumping Jack (Universal 1984, MAME universal/docastle.cpp, set `jjack`).

docastle board with the dorunrun address maps, as Do! Run Run. Main ROM at CPU
0000-1fff and 4000-9fff, stored without the gap: CPU 4000 is offset 0x2000.
CPU3 PROM (bprom2) is not used; the upper half of the color PROM is zero.
ROT270: gfx stored rotated (hw.docastle).
"""
from romconv.core.context import Context
from romconv.core.job import Job
from romconv.hw.docastle import convert_game

_MAIN = (("j1.bin", "12b0a6f84439b84dd09fe54436c765fc58f928e1"),   # 0000-1fff
         ("j3.bin", "756d7627f4dc2e9b24be7b0c4c80a9043cb4c322"),   # 4000-5fff
         ("j4.bin", "8461503179eb7798de6f9f6677eb18ebcd22d470"),   # 6000-7fff
         ("j2.bin", "1620a070a75115d7c35f44574a8b53ce137ce21a"))   # 8000-9fff
_SLAVE = ("j0.bin", "06412dbdc43ebd6d376a811f240a4c9ec43ca6e7")
_TILES = ("j5.bin", "2a92e0d0adb1abd029c5ee6e350a859fed3f0ae9")
_SPRITES = (("j6.bin", "4d399370422e22448d1680113d5bbe9894086a2b"),
            ("j7.bin", "81b881eda0bf60f52dadf22aafc9ca7162fd1540"),
            ("j8.bin", "be631af9525262cf98c982b88cb97d3287366731"),
            ("j9.bin", "a38f7c9a21e37c7b903497e8170f64a378df730e"))
_PROM = ("bprom1.bin", "5eb417478669560f447a0a0e6fe93af27804590f")


def _convert(ctx: Context) -> None:
    convert_game(ctx, "jjack",
                 main=b"".join(ctx.rom(n, s) for n, s in _MAIN),
                 slave=ctx.rom(*_SLAVE),
                 tiles=ctx.rom(*_TILES),
                 sprites=b"".join(ctx.rom(n, s) for n, s in _SPRITES),
                 prom=ctx.rom(*_PROM), rotated=True)


JOB = Job(name="jjack", convert=_convert, machine="jjack", zips=("jjack.zip",), plan=True)
