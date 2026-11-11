from romconv import registry
from romconv.games import vangrd2
from romconv.hw import snk

_COLORS = 0x400
_SP16_PLANE = 0x2000  # RGN_FRAC(1,3) of the 0x6000 sp16 region


def test_job_registered():
    job = vangrd2.JOB
    assert job.name == "vangrd2" and job.machine == "vangrd2" and job.plan
    assert job.zips == ("vangrd2.zip",)
    assert {j.name: j for j in registry.ALL}["vangrd2"] is job


def test_rom_sizes():
    # MAME ROM_START( vangrd2 ): A 4 x 8K, B 3 x 8K, sound 2 x 8K
    assert vangrd2._CPU_A_BYTES == 0x8000
    assert vangrd2._CPU_B_BYTES == 0x6000
    assert vangrd2._SOUND_BYTES == 0x4000


def test_cpu_a_region_order():
    # p3.11a sits at 0x2000, p2.12a at 0x4000
    assert [name for name, _ in vangrd2._CPU_A] == ["p1.9a", "p3.11a", "p2.12a", "p4.14a"]


def test_gfx_counts():
    assert len(vangrd2._decode_tiles(bytes(0x2000))) == 256
    assert len(vangrd2._decode_sp16(bytes(3 * _SP16_PLANE))) == 256


def test_proms_in_region_order():
    assert [name for name, _ in vangrd2._PROMS] == ["mb7054.3j", "mb7054.4j", "mb7054.5j"]


def test_palette_formula():
    p = [bytearray(_COLORS) for _ in range(3)]
    p[0][5], p[1][5], p[2][5] = 0x0f, 0x0f, 0x0f
    assert snk.palette_rgb(*map(bytes, p))[5] == (0xff, 0xff, 0xff)
