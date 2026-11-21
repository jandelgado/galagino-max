from romconv import registry
from romconv.games import bosconian


def test_job_registered():
    job = bosconian.JOB
    assert job.name == "bosconian" and job.machine == "bosconian" and job.plan
    assert job.zips == ("bosco.zip", "namco50.zip")
    assert job.deps == ("namco54",)
    assert {j.name: j for j in registry.ALL}["bosconian"] is job


def test_sprite_layout():
    # spritelayout_bosco x order: pixels 0-3 from byte 8, 4-7 from 16, 8-11 from 24, 12-15 from 0;
    # planes {0, 4}: bit 0 of a nibble is the MSB pen bit. Byte 8 = 0x10 -> pixel 3 = pen 2.
    data = bytearray(64)
    data[8] = 0x10
    data[0] = 0x01
    spr = bosconian._decode_sprites(bytes(data))
    assert len(spr) == 1
    assert spr[0][0][3] == 2 and spr[0][0][15] == 1
    assert sum(p for row in spr[0] for p in row) == 3


def test_stars_count():
    stars = bosconian._stars()
    assert len(stars) == 256
    for s in range(4):
        assert sum(1 for _, st, _ in stars if st == s) == 64
    positions = [p for p, _, _ in stars]
    assert positions == sorted(positions) and positions[-1] < 65535
    assert all(0 <= c < 64 for _, _, c in stars)


def test_voice_table():
    # sample n spans table[n - 1] .. table[n], low bytes at 0x00, high at 0x10
    rom = bytearray(0x3000)
    ends = [0x0021, 0x091a, 0x121a, 0x1a11, 0x21f5, 0x2a08]
    for i, e in enumerate(ends):
        rom[i], rom[0x10 + i] = e & 0xff, e >> 8
    assert bosconian._voice_samples(bytes(rom)) == 5


def test_dots_transparent_pens():
    # dotlayout: 4x4, a byte per pixel, rows 4 bytes apart; planes {5, 6, 7} = masks 0x04 (MSB),
    # 0x02, 0x01; pens 4-7 transparent (transmask 0xf0)
    data = bytearray(0x100)
    data[0] = 0x04      # shape 0, pixel (0, 0): pen 4 -> transparent
    data[4] = 0x01      # pixel (0, 1): pen 1
    data[16] = 0x02     # shape 1, pixel (0, 0): pen 2
    dots = bosconian._decode_dots(bytes(data))
    assert len(dots) == 8 and all(len(d) == 16 for d in dots)
    assert dots[0][0] == bosconian.DOT_CLEAR and dots[0][4] == 1 and dots[1][0] == 2
