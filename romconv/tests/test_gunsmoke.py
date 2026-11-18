from romconv import registry
from romconv.games import gunsmoke
from romconv.hw import capcom


def test_job_registered():
    job = gunsmoke.JOB
    assert job.name == "gunsmoke" and job.machine == "gunsmoke" and job.plan
    assert job.zips == ("gunsmoke.zip",)
    assert {j.name: j for j in registry.ALL}["gunsmoke"] is job


def test_gfx_counts():
    # MAME gunsmoke layouts: chars 1024 (16 KB), tiles 512 (256 KB), sprites 2048 (256 KB)
    assert len(capcom.decode_chars(bytes(0x4000))) == 1024
    assert len(capcom.decode_tiles(bytes(0x40000))) == 512
    assert len(capcom.decode_sprites(bytes(0x40000))) == 2048


def test_main_rom_chunks():
    # gs03 fixed 0000-7fff, gs04 = pages 0-1, gs05 = pages 2-3 of the 8000-bfff bank
    rom = bytes([1]) * 0x8000 + bytes([2]) * 0x8000 + bytes([3]) * 0x8000
    fixed, p01, p23 = gunsmoke._split_main(rom)
    assert (len(fixed), len(p01), len(p23)) == (0x8000, 0x8000, 0x8000)
    assert fixed[0] == 1 and p01[0] == 2 and p23[0] == 3


def test_char_pen_masks_mark_lookup_f():
    # char lookup 09d: pen of color c is lut[4 * c + pen]; 0x4f (lookup & 15 == 15) is transparent
    lut = bytearray(128)
    lut[4 * 3 + 1] = 0x0f
    lut[4 * 5 + 3] = 0x1f  # only the low nibble counts
    masks = gunsmoke._char_pen_masks(bytes(lut))
    assert len(masks) == 32
    assert masks[3] == 0b0010 and masks[5] == 0b1000 and masks[0] == 0


def test_color_table_pens():
    # chars lut | 0x40, tiles lut | bank(&3) << 4, sprites lut | bank(&7) << 4 | 0x80
    assert gunsmoke._char_ct(bytes([0x05] * 128))[0] == 0x45
    assert gunsmoke._bg_ct(bytes([0x0a] * 256), bytes([0xff] * 256))[7] == 0x3a
    assert gunsmoke._spr_ct(bytes([0x0a] * 256), bytes([0xff] * 256))[7] == 0xfa
