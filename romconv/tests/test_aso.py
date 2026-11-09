from romconv import registry
from romconv.games import aso
from romconv.hw import snk

_COLORS = 0x400
_SP16_FILE = 0x8000   # each sp16 ROM: 32 KB, halves swapped by ROM_CONTINUE
_SP16_PLANE = 0x8000  # RGN_FRAC(1,3) of the 0x18000 sp16 region


def test_job_registered():
    job = aso.JOB
    assert job.name == "aso" and job.machine == "aso" and job.plan
    assert job.zips == ("aso.zip",)
    assert {j.name: j for j in registry.ALL}["aso"] is job


def test_sp16_halves_swapped():
    # MAME ROM_LOAD at +0x4000, ROM_CONTINUE at +0: the second half comes first
    f = b"A" * 0x4000 + b"B" * 0x4000
    region = aso._sp16_region([f, f, f])
    assert len(region) == 3 * _SP16_FILE
    assert region[:0x4000] == b"B" * 0x4000 and region[0x4000:0x8000] == b"A" * 0x4000


def test_sp16_count_and_top_plane():
    rom = bytearray(3 * _SP16_PLANE)
    rom[2 * _SP16_PLANE] = 0x01  # STEP8(7,-1): pixel 0 is bit 0 of the last plane
    sprites = aso._decode_sp16(bytes(rom))
    assert len(sprites) == 1024
    assert sprites[0][0][0] == 4 and sprites[0][0][1] == 0


def test_bg_tile_count():
    assert len(aso._decode_bg(bytes(0x8000))) == 1024


def _proms(entry: int, r: int, g: int, b: int) -> tuple[bytes, bytes, bytes]:
    p = [bytearray(_COLORS) for _ in range(3)]
    p[0][entry], p[1][entry], p[2][entry] = r, g, b
    return bytes(p[0]), bytes(p[1]), bytes(p[2])


def test_shared_tnk3_palette():
    assert snk.palette_rgb(*_proms(0, 0x0f, 0x0f, 0x0f))[0] == (0xff, 0xff, 0xff)
    sprite, bg = snk.shadows(list(range(_COLORS)))
    assert sprite == list(range(0x200, 0x280)) and bg == list(range(0x280, 0x380))
