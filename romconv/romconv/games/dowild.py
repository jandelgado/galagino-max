"""Mr. Do's Wild Ride (Universal 1984, MAME universal/docastle.cpp, set `dowild`).

docastle board with the dorunrun address maps, as Do! Run Run. Main ROM at CPU
0000-1fff and 4000-9fff, stored without the gap: CPU 4000 is offset 0x2000.
CPU3 PROM (8300b-2) is not used. ROT0: gfx stored unrotated (hw.docastle).
"""
from romconv.core.context import Context
from romconv.core.job import Job
from romconv.hw.docastle import convert_game

_MAIN = (("w1", "8d0cedde09a893ff67db0cb8e239babeb2cb3701"),   # 0000-1fff
         ("w3", "4cf59459d521c725e41bbd9363fb58bffdad13a2"),   # 4000-5fff
         ("w4", "c746f5506a541b25a7ca6fc754fbdb94212f7178"),   # 6000-7fff
         ("w2", "048a68976d313015ff40f411d5c89d318fd9bb04"))   # 8000-9fff
_SLAVE = ("w10", "827e2e3b140c4df2fd8780d7d05dc45694cf8f02")
_TILES = ("w5", "c8c15bf9ab2401052ec80fdfc8fe124c6aa52521")
_SPRITES = (("w6", "52c1157d7df84fef754cd9466a70df7e53bc837f"),
            ("w7", "ef37a26f0c2960fc55ff800da5d4d9c3d54270c2"),
            ("w8", "ea7bb11c8e51fe69b5ecba4e4806ec8a8e4961d7"),
            ("w9", "1cc017b4606d1f6d70cc6cdaf9cf7797dd552b4b"))
_PROM = ("dowild.clr", "159abdb62cb8bf3167d9fdc26038fb485219af7c")


def _convert(ctx: Context) -> None:
    convert_game(ctx, "dowild",
                 main=b"".join(ctx.rom(n, s) for n, s in _MAIN),
                 slave=ctx.rom(*_SLAVE),
                 tiles=ctx.rom(*_TILES),
                 sprites=b"".join(ctx.rom(n, s) for n, s in _SPRITES),
                 prom=ctx.rom(*_PROM), rotated=False)


JOB = Job(name="dowild", convert=_convert, machine="dowild", zips=("dowild.zip",), plan=True)
