from romconv import registry
from romconv.games import hal21
from romconv.hw import snk

_COLORS = 0x400
_SP16_PLANE = 0x4000  # RGN_FRAC(1,3) of the 0xc000 sp16 region


def test_job_registered():
    job = hal21.JOB
    assert job.name == "hal21" and job.machine == "hal21" and job.plan
    assert job.zips == ("hal21.zip",)
    assert {j.name: j for j in registry.ALL}["hal21"] is job


def test_rom_sizes():
    # MAME ROM_START( hal21 ): A 4 x 8K, B 5 x 8K, sound 16K
    assert hal21._CPU_A_BYTES == 0x8000
    assert hal21._CPU_B_BYTES == 0xa000
    assert hal21._SOUND_BYTES == 0x4000


def test_gfx_counts():
    assert len(hal21._decode_tx(bytes(0x2000))) == 256
    assert len(hal21._decode_bg(bytes(0x4000))) == 512
    assert len(hal21._decode_sp16(bytes(3 * _SP16_PLANE))) == 512


def test_proms_in_region_order():
    # proms region: 3.7k @0, 2.8k @0x400, 1.9k @0x800 = color_prom[i], [i + 0x400], [i + 0x800]
    assert [name for name, _ in hal21._PROMS] == ["3.7k", "2.8k", "1.9k"]


def test_palette_shared_with_tnk3():
    p = [bytearray(_COLORS) for _ in range(3)]
    p[0][5], p[1][5], p[2][5] = 0x0f, 0x0f, 0x0f
    assert snk.palette_rgb(*map(bytes, p))[5] == (0xff, 0xff, 0xff)
