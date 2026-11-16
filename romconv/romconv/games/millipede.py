"""Convert the MAME milliped (Millipede) ROM set into galagino headers."""
from romconv.core.context import Context
from romconv.core.job import Job
from romconv.emit.write import write_bytes
from romconv.gfx.rom import rom_bytes_all
from romconv.hw.centipede import write_gfx
from romconv.plan.budget import check_budget

# MAME milliped: name -> SHA1. Sync PROM 136001-213.e7 is not needed and
# dropped, as is the millipdd hack in the same archive.
_PROGRAM = (
    ("136013-104.mn1", "b595d6a0f5d3c611ade1b83a94c3b909d2124dc4"),
    ("136013-103.l1", "9c1d0bbc20bf25dd21761a311fd1ed80aa029241"),
    ("136013-102.jk1", "9fe40db55ba1d20d4f11704f7f5df9ff75b87f30"),
    ("136013-101.h1", "ab06b1fd80271849946f90757b3837b617394929"),
)
_GFX = (
    ("136013-107.r5", "4c7ea33d9501456ee8f5a642da7d6c972f2bb90d"),
    ("136013-106.p5", "602fcc7290f9f4eacb841c76665961ebf4307f80"),
)


def _convert(ctx: Context) -> None:
    total = write_bytes(ctx, "millipede_rom.h", "millipede_rom", rom_bytes_all(ctx, _PROGRAM),
                  "Main M6502 ROM, 16 KiB mapped at 0x4000-0x7fff.", __file__)
    # tiles: gfx codes 0x40..0x7f (bank 0) and 0xc0..0xff (bank 1), MAME milliped_get_tile_info
    tile_codes = [0x40 + (t & 0x3f) + (t >> 6) * 0x80 for t in range(128)]
    total += write_gfx(ctx, "millipede", rom_bytes_all(ctx, _GFX), tile_codes)
    check_budget(ctx, total)


JOB = Job(name="millipede", convert=_convert, machine="millipede", zips=("milliped.zip",))
