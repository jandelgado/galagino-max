"""Space Invaders Part II (Taito 1979, MAME midw8080/8080bw.cpp, set `invadpt2`).

Space Invaders board plus a color board. CPU ROM at 0000-1fff and 4000-47ff,
stored without the gap: CPU 4000 is offset 0x2000. Color PROMs: one 3 bit
color per 8x8 cell of the screen, one PROM per player. Shot and invader hit
samples are Space Invaders' (invaders job).
"""
from romconv.core.context import Context
from romconv.core.job import Job
from romconv.emit.asset import emit_compressed
from romconv.emit.write import banner

_CPU = (("pv01", "ff617872784c28ed03591aefa9f0519e5651701f"),   # 0000-07ff
        ("pv02", "8d68654d54d075c0f0d7f63c87ff4551ce8b7fbf"),   # 0800-0fff
        ("pv03", "ea959bf06c9930d83a07559e191a28641efb07ac"),   # 1000-17ff
        ("pv04", "a967b155f15f8432222fcc78b23121b00c405c5c"),   # 1800-1fff
        ("pv05", "6a31a37586782ce421a7d2cffd8f958c00b7b415"))   # 4000-47ff
_PROMS = (("pv06.1", "a5fabffa73ca740909e23b9530936f9274dff356"),   # player 1
          ("pv07.2", "7fa4d4aef85473b1b4f18734230c164e72be44e7"))   # player 2
_COLOR_BITS = 0x07


def _convert(ctx: Context) -> None:
    rom = b"".join(ctx.rom(n, s) for n, s in _CPU)
    colors = bytes(b & _COLOR_BITS for n, s in _PROMS for b in ctx.rom(n, s))
    for name, data in (("invadpt2_rom", rom), ("invadpt2_colors", colors)):
        with ctx.header(f"{name}.h") as f:
            f.write(banner(__file__))
            f.write('#pragma once\n#include "../../emulation/asset.h"\n')
            emit_compressed(f, name, "unsigned char", "", len(data), list(data))
    ctx.log.info(f"invadpt2: Arena {len(rom) + len(colors)} bytes + Space Invaders' samples")


JOB = Job(name="invadpt2", convert=_convert, machine="invadpt2", zips=("invadpt2.zip",), deps=("invaders",))
