# Pole Position (Namco 1982), MAME namco/polepos.cpp ROM_START( polepos ), files of
# romszip/polepos.zip. Z80 + two Z8002; the 54xx program comes from the namco54 job.
#
# Z8002 ROMs: ROM_LOAD16_BYTE pairs, the even file holds the high byte of each word (the
# Z8002 is big endian). Emitted as words as the CPU reads them; the machine maps them
# little-endian in its page table. Each region is 0x8000 bytes with ROMREGION_ERASE00: only
# the 0x4000 bytes of ROM are emitted, the machine maps 0x4000-0x7fff to zeros.
from romconv.core.context import Context
from romconv.core.job import Job
from romconv.emit.asset import emit_compressed
from romconv.plan.budget import log_sizes


def _words(hi: bytes, lo: bytes) -> list[int]:
    """Big-endian words from the even (high byte) and odd (low byte) ROM files."""
    return [h << 8 | l for h, l in zip(hi, lo)]


def _convert(ctx: Context) -> None:
    z80 = (ctx.rom("pp3_9.6h", "88a1d4eefacbcf7d0e59edc0110edf225cad15c4") +
           ctx.rom("pp1_10b.5h", "460326a6cea201db2df813013c95562a222ea95d"))
    sub1 = _words(ctx.rom("pp3_2.8l", "92424c1042f520af115fb271fc11f4914a346ae2"),
                  ctx.rom("pp3_1.8m", "69f3e2e871f1cdc1efee91688acad4417683474d"))
    sub2 = _words(ctx.rom("pp3_6.4l", "41745f5b6b0af2cb1ee80843194c070eac9e74e7"),
                  ctx.rom("pp3_5.4m", "d5fd657a9197f1751f6fca430d3ef18d37ed774e"))

    with ctx.header("polepos_rom_z80.h") as f:
        emit_compressed(f, "polepos_rom_z80", "unsigned char", "", len(z80), list(z80))
    for name, words in (("polepos_rom_sub1", sub1), ("polepos_rom_sub2", sub2)):
        with ctx.header(f"{name}.h") as f:
            emit_compressed(f, name, "unsigned short", "", len(words), words)

    log_sizes(ctx, {"z80": len(z80), "sub1": 2 * len(sub1), "sub2": 2 * len(sub2)})


# namco54_rom.h comes from the namco54 job (sound, Task 7)
JOB = Job(name="polepos", convert=_convert, machine="polepos", zips=("polepos.zip",), deps=("namco54",))
