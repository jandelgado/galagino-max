"""Convert the MAME astdelux (Asteroids Deluxe rev 3) ROM set into galagino headers."""
from romconv.core.context import Context
from romconv.core.job import Job
from romconv.hw.atari import convert_vector

# MAME astdelux: name -> SHA1. The DVG state PROM 034602-01.c8 is dropped:
# the machine decodes the display list at a high level.
_PROGRAM = (
    ("036430-02.d1", "abe262193ec8e1981be36928e9a89a8ac95cd0ad"),
    ("036431-02.ef1", "aa2099b8fc62a79879efeea70ea1e9ed77e3e6f0"),
    ("036432-02.fh1", "198218cd2f43f8b83e4463b1f3a8aa49da5015e4"),
    ("036433-03.j1", "bf10ffb0c4870e777d6b509cbede35db8bb6b0b8"),
)
_VECTOR = (
    ("036800-02.r2", "cebaa1b91b96e8b80f2b2c17c6fd31fa9f156386"),
    ("036799-01.np2", "1956a12bccb5d3a84ce0c1cc10c6ad7f64e30b40"),
)


def _convert(ctx: Context) -> None:
    convert_vector(ctx, "astdelux", _PROGRAM, _VECTOR,
                   "Main M6502 ROM, 8 KiB mapped at 0x6000-0x7fff.",
                   "DVG vector ROM (and some 6502 code), 4 KiB mapped at 0x4800-0x57ff.",
                   program_bytes=0x2000, vector_bytes=0x1000)


JOB = Job(name="astdelux", convert=_convert, machine="astdelux", zips=("astdelux.zip",))
