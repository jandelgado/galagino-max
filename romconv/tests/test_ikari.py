from romconv import registry
from romconv.games import ikari
from romconv.hw import snk

_SP16_PLANE = 0x8000   # RGN_FRAC(1,3) of the 0x18000 sp16 region
_SP32_PLANE = 0x10000  # RGN_FRAC(1,3) of the 0x30000 sp32 region


def test_job_registered():
    job = ikari.JOB
    assert job.name == "ikari" and job.machine == "ikari" and job.plan
    assert job.zips == ("ikari.zip",)
    assert {j.name: j for j in registry.ALL}["ikari"] is job


def test_sp16_top_plane_is_pen_4():
    rom = bytearray(3 * _SP16_PLANE)
    rom[2 * _SP16_PLANE] = 0x01  # STEP8(7,-1): pixel 0 is bit 0
    sprites = ikari._decode_sp16(bytes(rom))
    assert len(sprites) == 1024
    assert sprites[0][0][0] == 4 and sprites[0][0][1] == 0
    assert snk.lines(sprites[0], 4)[0] & 0xf == 4


def test_sp32_last_column_of_first_row():
    rom = bytearray(3 * _SP32_PLANE)
    rom[2 * _SP32_PLANE + 3] = 0x80  # pixel 31: offset 24, bit 7
    sprites = ikari._decode_sp32(bytes(rom))
    assert len(sprites) == 512
    assert sprites[0][0][31] == 4 and sprites[0][0][30] == 0
    words = snk.lines(sprites[0], 4)
    assert len(words) == 128 and words[31 * 4] & 0xf == 4


def test_packed_lsb_low_nibble_first():
    tile = bytearray(32)
    tile[0] = 0x21
    chars = ikari._decode_tx(bytes(tile))
    assert chars[0][0][:2] == [1, 2]
    bg = ikari._decode_bg(bytes(128))
    assert len(bg) == 1 and len(bg[0]) == 16


def test_lines_put_y_in_nibbles_of_column_words():
    tile = [[0] * 16 for _ in range(16)]
    tile[9][2] = 0xa  # y 9, x 2: column 2, second word, nibble 1
    words = snk.lines(tile, 4)
    assert words[2 * 2 + 1] == 0xa << 4
