import pytest

from romconv import registry
from romconv.core.context import Context
from romconv.core.errors import ConversionError
from romconv.games import (hero, ladybug, llander, mario, megazone, mhavoc, mikie, millipede, missile, motorace,
                           mpatrol, mspacman, nibbler, pbaction, phoenix, pleiads, polepos, polepos2,
                           pooyan)
from romconv.games.mario.palette import rgb_palette
from romconv.gfx.cells import cell_words
from romconv.gfx.color import rgb565_swapped
from romconv.hw import snk6502

JOBS = (hero.JOB, ladybug.JOB, llander.JOB, mario.JOB, megazone.JOB, mhavoc.JOB, mikie.JOB, millipede.JOB,
        missile.JOB, motorace.JOB, mpatrol.JOB, mspacman.JOB, nibbler.JOB, pbaction.JOB, phoenix.JOB,
        pleiads.JOB, polepos.JOB, polepos2.JOB, pooyan.JOB)


def _ctx(job, paths, log):
    return Context(job, paths, (), log)


def test_job_shapes():
    jobs = {j.name: j for j in JOBS}
    assert len(jobs) == 19
    assert {n for n, j in jobs.items() if j.plan} == {"pbaction", "polepos", "polepos2"}
    assert jobs["mspacman"].deps == ("pacman",)
    # program from the plain or the encrypted bootleg; parent's graphics
    assert jobs["mspacman"].zips == ("mspacmab.zip", "mspacmbe.zip", "mspacman.zip")
    assert jobs["millipede"].zips == ("milliped.zip",) and jobs["nibbler"].zips == ("nibblerp.zip",)
    assert jobs["hero"].zips == ("H.E.R.O..zip",)
    assert jobs["polepos"].zips == ("polepos.zip",) and jobs["polepos"].deps == ("namco54",)
    assert jobs["polepos2"].zips == ("polepos2.zip",) and jobs["polepos2"].deps == ("namco54",)
    assert all(j.machine == j.name for j in jobs.values())


def test_registered():
    registered = {j.name: j for j in registry.ALL}
    for job in JOBS:
        assert registered[job.name] is job
    assert "pacman" in {j.name for j in registry.resolve(["mspacman"])}


@pytest.mark.parametrize("job", [j for j in JOBS if j is not hero.JOB], ids=lambda j: j.name)
def test_missing_zip_is_a_conversion_error_naming_the_zip(job, paths, log):
    with pytest.raises(ConversionError, match=job.zips[0].replace(".", r"\.")):
        job.convert(_ctx(job, paths, log))


def test_missing_member_names_zip_and_file(paths, log, make_zip):
    make_zip("llander.zip", {"other": b""})
    with pytest.raises(ConversionError, match=r"llander\.zip.*034572-02\.f1"):
        llander.JOB.convert(_ctx(llander.JOB, paths, log))


def test_hero_needs_a_cart(paths, log):
    # no H.E.R.O..zip: the loose PAL cart is the fallback, and it is missing too
    with pytest.raises(ConversionError, match=r"H\.E\.R\.O\.-pal\.bin"):
        hero.JOB.convert(_ctx(hero.JOB, paths, log))


def test_hero_palettes():
    assert len(hero._STELLA_PAL) == 128 and len(hero._NTSC_IQ) == 16
    assert hero._ntsc_rgb(0) == [0, 0, 0]
    assert all(0 <= c <= 255 for i in range(128) for c in hero._ntsc_rgb(i))
    # PAL hue 1 is NTSC hue 1 mapped to PAL 2, luminance kept
    assert hero._pal_rgb((1 << 3) | 5) == [hero._STELLA_PAL[(2 << 3) | 5] >> 16,
                                           (hero._STELLA_PAL[(2 << 3) | 5] >> 8) & 255,
                                           hero._STELLA_PAL[(2 << 3) | 5] & 255]
    assert hero._palette("p", hero._ntsc_rgb).startswith("static const uint16_t p[128] = {\n")


def test_polepos_words_even_file_is_high_byte():
    assert polepos._words(b"\x12\xab", b"\x34\xcd") == [0x1234, 0xabcd]


def test_polepos2_rom_set():
    roms = polepos2._ROMS
    # sub2: 0000-3fff and 4000-5fff; gfx4 complete (no zero holes); 52xx in MAME region order
    assert [hi[0] for hi, _ in roms.sub2] == ["pp4_6.4l", "pp4_8.3l"]
    assert len(roms.big) == 8 and all(r is not None for r in roms.big)
    assert [r[0] for r in roms.voice] == ["pp1_11.2e", "pp1_13.1e", "pp1_12.2f", "pp1_14.1f"]
    assert [o for o, _ in roms.proms] == [o for o, _ in polepos._POLEPOS.proms]


def test_polepos_resistor_weights():
    assert [polepos._level(1 << b) for b in range(4)] == [0x0e, 0x1f, 0x43, 0x8f]
    assert polepos._level(15) == 0xff and polepos._level(0) == 0


def test_polepos_sprite_planes():
    # bigspritelayout / smallspritelayout planes { 0, 4, half + 0, half + 4 }, plane 0 the MSB
    for size in (16, 32):
        lo, hi = bytearray(0x2000), bytearray(0x2000)
        lo[0], hi[0] = 0x80, 0x08   # pixel 0: planes 0 and 3
        lo[1] = 0x40                # pixel 5 (x offsets 0-3, 8-11): bit 1 of byte 1, plane 0
        tiles = polepos._sprites(bytes(lo) + bytes(hi), size)
        assert len(tiles) == 0x2000 * 8 // (size * size * 2)
        assert tiles[0][0][0] == 0b1001 and tiles[0][0][5] == 0b1000
        assert all(tiles[0][y][x] == 0 for y in range(size) for x in range(size) if (x, y) not in ((0, 0), (5, 0)))


def test_polepos_color_tables():
    proms = bytearray(0x1000)
    proms[0x000], proms[0x100], proms[0x200] = 15, 0, 1    # color 0: red 0xff, blue 0x0e
    proms[0x020 + 2] = 15                                  # color 0x22 (alpha, lower half): red
    proms[0x300 + 1], proms[0x300 + 2] = 15, 2             # alpha color 0: pen 1 clear, pen 2 -> 0x22 / 0x62
    proms[0xc00 + 16 * 3 + 4] = 15                         # sprite color 3 pen 4 clear
    proms[0x500], proms[0x600], proms[0x700] = 1, 2, 3     # vertical position 0
    t = polepos._color_tables(bytes(proms))

    assert t["palette"][0] == rgb565_swapped(0xff, 0, 0x0e) and len(t["palette"]) == 128
    assert t["alpha"][2] == t["palette"][0x22] == rgb565_swapped(0xff, 0, 0)
    assert t["alpha"][256 + 2] == t["palette"][0x62] and len(t["alpha"]) == 512
    assert t["opaque"][0] == 0b1101 and t["opaque"][1] == 0b1111
    assert t["opaque"][64 + 3] == 0xffef and t["opaque"][64] == 0xffff and len(t["opaque"]) == 128
    assert len(t["background"]) == 256 and len(t["road"]) == 1024 and len(t["sprite"]) == 2048
    assert t["road"][0] == t["palette"][0x40] and t["sprite"][1024] == t["palette"][0x50]
    assert t["vpos"][0] == 0x321 and len(t["vpos"]) == 256


def test_ladybug_gfx_decoders():
    data = bytearray(0x2000)
    data[0], data[0x1000] = 0x01, 0x01  # x 0 y 0 in both planes -> pen 3
    words = ladybug._decode_tiles(data)
    assert len(words) == 512 * 8 and words[0] == 3 and words[1] == 0
    assert len(ladybug._decode_sprites(bytes(0x2000))) == 128 * 16


def test_ladybug_colormaps():
    # inverted PROM outputs: 0xff is black, 0x00 white
    assert ladybug._rgb_palette(bytes([0xFF, 0x00])) == [0x0000, 0xFFFF]
    chars, sprites = ladybug._colormaps(bytes(32), bytes(32))
    assert len(chars) == 8 and len(sprites) == 16
    assert all(pens == [0, 0xFFFF, 0xFFFF, 0xFFFF] for pens in chars + sprites)
    # sprite colors 8-15 from the lookup PROM's high nibble, bits reversed
    palette = bytes([0xFF] * 8 + [0x00] + [0xFF] * 23)  # only color 8 white
    _, sprites = ladybug._colormaps(palette, bytes([0x10] * 32))
    assert sprites[0] == [0, 0, 0, 0] and sprites[8] == [0, 0xFFFF, 0xFFFF, 0xFFFF]


def test_mario_data_files():
    # inverted PROM: 0xff is black; MAME's palette for 00 is near white
    pal = rgb_palette(bytes(range(256)))
    assert len(pal) == 256 and pal[0xff] == (0, 0, 0) and pal[0x00] == (254, 252, 255)
    pcms = mario.samples()
    assert list(pcms) == ["walk0", "walk1", "skid"]
    for pcm in pcms.values():
        assert len(pcm) > 100 and pcm.dtype.name == "int8"
    # walk ends in the thump of the one-shot falling, close to full scale
    assert pcms["walk0"].min() < -90 and pcms["skid"].min() > -40


def test_motorace_bitswap_and_decrypt():
    assert motorace._bitswap8(0b00000001, 0, 1, 2, 3, 4, 5, 6, 7) == 0b10000000
    assert motorace._bitswap16(1, 0, *range(1, 16)) == 0x8000
    out = motorace._decrypt_motorace(bytes(range(256)) * 32)
    assert len(out) == 0x2000 and sorted(out) != list(out)


def test_motorace_gfx_orientation():
    # pixel 0 = bit 7, plane 2 = pen bit 2
    assert motorace._plane_pixels(b"\x80", b"\x00", b"\x01", 0) == [1, 0, 0, 0, 0, 0, 0, 4]
    # ROT270: native top row becomes the left column, native x 0 the bottom row
    assert motorace._rot270([[1, 2], [3, 4]]) == [[2, 4], [1, 3]]


def test_motorace_cells_are_rotated_pixel0_low():
    # sprite: native pixel (x 0, y 0) lands at screen row 15, column 0; (x 15, y 0) at row 0
    native = [[0] * 16 for _ in range(16)]
    native[0][0] = 5
    native[0][15] = 3
    native[15][15] = 7
    cell = motorace._rot270(native)
    words = cell_words(cell, 3)
    assert len(words) == 32
    assert words[0] == 3 and words[1] == 7 << 28 and words[30] == 5
    pens = [[(w >> (4 * x)) & 0xF for x in range(8)] for w in words]
    assert pens == [row[h:h + 8] for row in cell for h in (0, 8)]


def test_motorace_prom_colors():
    assert motorace._prom_rgb(0) == (0, 0, 0)
    assert motorace._prom_rgb(0xff) == (0xff, 0xff, 0xff)


def test_mpatrol_decoding_helpers():
    assert len(mpatrol._decode_chars(bytes(0x2000))) == 512
    assert len(mpatrol._decode_sprites(bytes(0x4000))) == 128
    # background decode needs the 0xff fill to be solid pen 3 below row 64
    bg = mpatrol._decode_bg(bytes(0x1000))
    assert len(bg) == 64 and len(bg[0]) == 256
    pals = mpatrol._palettes([0] * 512, [0xff] * 32, [0] * 32)
    assert pals[0][0] == (0, 0, 0) and pals[1][0] == (255, 255, 255)


def test_mspacman_rejects_another_bootleg_dump(paths, log, make_zip):
    make_zip("mspacmab.zip", {f"boot{n}": bytes(0x1000) for n in range(1, 7)})
    with pytest.raises(ConversionError, match=r"boot1: SHA-1 mismatch"):
        mspacman.JOB.convert(_ctx(mspacman.JOB, paths, log))


def test_mspacman_takes_the_encrypted_bootleg_without_the_plain_one(paths, log, make_zip):
    make_zip("mspacmbe.zip", {"boot1": bytes(0x1000)})
    with pytest.raises(ConversionError, match=r"mspacmbe\.zip: boot1: SHA-1 mismatch"):
        mspacman.JOB.convert(_ctx(mspacman.JOB, paths, log))


def test_mspacman_without_a_program_zip_names_both(paths, log, make_zip):
    make_zip("mspacman.zip", {"5e": bytes(0x1000)})
    with pytest.raises(ConversionError, match=r"mspacmab\.zip.*mspacmbe\.zip"):
        mspacman.JOB.convert(_ctx(mspacman.JOB, paths, log))


def test_mspacman_decrypt_swaps_a0_a1_where_a3_is_low():
    plain = bytes(range(16))
    scrambled = bytes([0, 2, 1, 3, 4, 6, 5, 7, 8, 9, 10, 11, 12, 13, 14, 15])
    assert mspacman._decrypt_boot2(plain) == scrambled
    assert mspacman._decrypt_boot2(scrambled) == plain


def test_pbaction_sprite32_check():
    quad = [[1] * 16 for _ in range(16)]
    s16 = [quad] * 256
    s32 = [[[1] * 32 for _ in range(32)] for _ in range(32)]
    pbaction._check_sprites32(s16, s32)
    s32[0][0][0] = 2
    with pytest.raises(AssertionError):
        pbaction._check_sprites32(s16, s32)


def test_phoenix_palette_and_tiles():
    # MAME phoenix_palette: resistor network levels (bit 1 alone is not black), pen i from
    # PROM entry bitswap(i: 6, 5, 1, 0, 4, 3, 2), range normalized
    lo, hi = bytes([0, 0] + [7] * 254), bytes([0, 7] + [7] * 254)
    palette = phoenix._decode_palette(lo, hi)
    assert len(palette) == 256 and palette[0] == palette[128] == 0 and palette[1] == 0xFFFF
    assert palette[4] not in (0, 0xFFFF)
    out = phoenix._decode_tile_pens(bytes([0x01] + [0] * 2047), bytes([0x01] + [0] * 2047))
    assert len(out) == 0x4000 and out[0] == 3


def test_phoenix_tile_rows_keep_pixel_0():
    p0 = bytearray(2048)
    p0[1] = p0[2] = 0x01  # tile 0, rows 1 and 2: pixel 0 set
    out = phoenix._decode_tile_pens(bytes(p0), bytes(2048))
    assert out[1 << 3] == 1 and out[2 << 3] == 1


def test_phoenix_panel_tiles():
    # the old render drew pens[code][7 - c][r] at panel row r, column c of a tile
    pens = bytes((i * 7) & 3 for i in range(0x4000))
    tiles = phoenix._panel_tiles(pens)
    assert len(tiles) == 256
    for code in (0, 1, 255):
        for r in range(8):
            for c in range(8):
                assert tiles[code][r][c] == pens[(code << 6) + (7 - c) * 8 + r]


def test_pleiads_sim_patch_and_palette():
    # MAME pens: 0 black, 7/7 white, 1/1 (pure red) ca1618
    prom = bytes([0, 1] + [7] * 254)
    palette = pleiads._palette(prom, prom)
    assert palette[0] == rgb565_swapped(0, 0, 0)
    assert palette[0x04] == rgb565_swapped(0xca, 0x16, 0x18)
    assert palette[0xff] == rgb565_swapped(255, 255, 255)


def test_pooyan_palette_and_pixels():
    pal = pooyan._convert_palette(bytes([0, 0xff] + [0] * 30))
    assert pal[0] == 0 and pal[1] == rgb565_swapped(255, 255, 255)
    assert pooyan._pixel4(bytes([0x80]), bytes([0]), 0, 0) == 1
    assert pooyan._pixel4(bytes([0]), bytes([0x80]), 0, 0) == 4
    char_colors, sprite_colors, transmask = pooyan._build_colormap(list(range(32)), bytes(256), bytes(256))
    assert len(char_colors) == len(sprite_colors) == 256 and transmask == [0xffff] * 16


def test_nibbler_crc_manifest_rejects_a_bad_dump(paths, log, make_zip):
    make_zip("nibblerp.zip", {"ic12": b"\x00" * 0x1000})
    ctx = _ctx(nibbler.JOB, paths, log)
    with pytest.raises(ConversionError, match="CRC32"):
        snk6502.load(ctx, nibbler._MANIFEST, "ic12")
    with pytest.raises(ConversionError, match="no file ic7"):
        snk6502.load(ctx, nibbler._MANIFEST, "ic7")


def test_mrgoemon_job():
    from romconv.games import mrgoemon
    job = mrgoemon.JOB
    assert job.name == "mrgoemon" and job.machine == "mrgoemon" and job.plan
    assert job.zips == ("mrgoemon.zip",)
    assert job in registry.ALL
