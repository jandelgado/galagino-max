"""Mr. Do's Castle (Universal 1983, MAME universal/docastle.cpp, set 1).

Main Z80 ROM 32 KB, slave Z80 ROM 16 KB, 512 tiles 8x8 and 256 sprites 16x16,
palette PROM 09c.bin (first 256 bytes used). CPU3 ROM (01d.bin) is not used: the
machine skips that CPU like MAME. ROT270: gfx stored rotated (hw.docastle).
"""
from romconv.core.context import Context
from romconv.core.job import Job
from romconv.hw.docastle import convert_game

_MAIN = (("01p_a1.bin", "e397d283e8b8e1c512495b777c0fe16f66bb1862"),
         ("01n_a2.bin", "f7b0c7466cd6a3854eda818c63663e3559dc7bc2"),
         ("01l_a3.bin", "0c9e4c402f82d61d573eb55b3e2e0c8b7c8b7028"),
         ("01k_a4.bin", "7195036727990932bc94b30405ebc2b8ea5b37a8"))
_SLAVE = ("07n_a0.bin", "de71d9f142f8d420aa097d7e56b03a06db2f85fd")
_TILES = ("03a_a5.bin", "8b34773bf7b7071fb5c8ff443a08befae3b545ea")
_SPRITES = (("04m_a6.bin", "1b1f79717e5c1a23eefb2d6df71ad95aac9f8be4"),
            ("04l_a7.bin", "cc016019efe0a2bc38c66fadf792c05f6cabeeaa"),
            ("04j_a8.bin", "f951e75af658623f3b0e18ff388990b2870fad53"),
            ("04h_a9.bin", "0f06c5d248c9c92f2a4636d259ab843339737969"))
_PROM = ("09c.bin", "99f4f2d0181bcaf389c16f127cc3e632d62ee417")


def _convert(ctx: Context) -> None:
    convert_game(ctx, "docastle",
                 main=b"".join(ctx.rom(n, s) for n, s in _MAIN),
                 slave=ctx.rom(*_SLAVE),
                 tiles=ctx.rom(*_TILES),
                 sprites=b"".join(ctx.rom(n, s) for n, s in _SPRITES),
                 prom=ctx.rom(*_PROM), rotated=True)


JOB = Job(name="docastle", convert=_convert, machine="docastle", zips=("docastle.zip",), plan=True)
