from romconv import registry
from romconv.games import tnk3
from romconv.hw import snk

_COLORS = 0x400
_SP16_PLANE = 0x4000  # RGN_FRAC(1,3) of the 0xc000 sp16 region


def test_job_registered():
    job = tnk3.JOB
    assert job.name == "tnk3" and job.machine == "tnk3" and job.plan
    assert job.zips == ("tnk3.zip",)
    assert {j.name: j for j in registry.ALL}["tnk3"] is job


def _proms(entry: int, r: int, g: int, b: int) -> tuple[bytes, bytes, bytes]:
    p = [bytearray(_COLORS) for _ in range(3)]
    p[0][entry], p[1][entry], p[2][entry] = r, g, b
    return bytes(p[0]), bytes(p[1]), bytes(p[2])


def test_palette_all_bits_white():
    # snk_v.cpp tnk3_palette: the 4 bits of each channel sum to 0xff
    rgb = tnk3._palette_rgb(*_proms(0, 0x0f, 0x0f, 0x0f))
    assert rgb[0] == (0xff, 0xff, 0xff)


def test_palette_bit_weights():
    # prom0 bit1 = red 0x1f; prom0 bit0 = green 0x8f; prom2 bit0 = blue 0x0e
    assert tnk3._palette_rgb(*_proms(1, 0x02, 0, 0))[1] == (0x1f, 0, 0)
    assert tnk3._palette_rgb(*_proms(2, 0x01, 0, 0))[2] == (0, 0x8f, 0)
    assert tnk3._palette_rgb(*_proms(3, 0, 0, 0x01))[3] == (0, 0, 0x0e)


def test_bg_tile_count_and_lines():
    tiles = tnk3._decode_bg(bytes(0x8000))
    assert len(tiles) == 1024
    words = snk.lines(tiles[0], 4)
    assert len(words) == 8  # one word (8 pens along native y) per native x


def test_chars_drop_reloaded_half():
    rom = bytes(range(256)) * 32  # 0x2000 bytes: 256 chars
    assert len(tnk3._decode_tx(rom)) == 256


def test_sp16_top_plane_is_pen_4():
    rom = bytearray(3 * _SP16_PLANE)
    rom[2 * _SP16_PLANE] = 0x01  # STEP8(7,-1): pixel 0 is bit 0
    sprites = tnk3._decode_sp16(bytes(rom))
    assert len(sprites) == 512
    assert sprites[0][0][0] == 4 and sprites[0][0][1] == 0


def test_shadow_tables():
    # shadow_table[i] = i | 0x200: sprite colors 0x000-0x07f, bg 0x080-0x17f
    pal = list(range(_COLORS))
    sprite, bg = tnk3._shadows(pal)
    assert sprite == list(range(0x200, 0x280))
    assert bg == list(range(0x280, 0x380))
