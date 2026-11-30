import zipfile
import zlib

import numpy as np
import pytest

from romconv import registry
from romconv.core.context import Context
from romconv.core.errors import ConversionError
from romconv.games import (alibaba, arkanoid, asteroids, atetris, berzerk, bnj, btime, bublbobl, bwidow, bzone,
                           cavenger, cbdash, ccastles, centipede, circusc, elevator, fantasy, game_1943, gberet,
                           gorf, gravitar, gyruss)
from romconv.games import galaxian
from romconv.games.bublbobl import sound_map
from romconv.gfx import gfxutil
from romconv.gfx.cells import cell_words
from romconv.gfx.color import prom_level_4bit, prom_rgb_332, rgb565_swapped
from romconv.hw import atari, snk6502

JOBS = (game_1943.JOB, alibaba.JOB, arkanoid.JOB, asteroids.JOB, atetris.JOB, berzerk.JOB, bnj.JOB, btime.JOB,
        bublbobl.JOB, bwidow.JOB, bzone.JOB, cavenger.JOB, cbdash.JOB, ccastles.JOB, centipede.JOB, circusc.JOB,
        *elevator.JOBS, fantasy.JOB, gberet.JOB, gorf.JOB, gravitar.JOB, gyruss.JOB)


def _ctx(job, paths, log):
    return Context(job, paths, (), log)


def test_job_shapes():
    jobs = {j.name: j for j in JOBS}
    assert len(jobs) == 26
    assert {n for n, j in jobs.items() if j.plan} == {"1943", "bnj", "btime", "bublbobl"}
    assert jobs["btime"].machine == "burgertime" and jobs["bnj"].deps == ("btime",)
    assert jobs["alibaba"].deps == ("pacman",)
    assert jobs["jungleh"].zips == ("junglek.zip",) and jobs["elevator"].zips == ("elevator.zip",)
    assert jobs["alpine"].zips == ("alpine.zip",) and jobs["alpine"].machine == "alpine"
    assert jobs["bioatack"].zips == ("bioatack.zip",) and jobs["bioatack"].machine == "bioatack"
    assert jobs["spacecr"].zips == ("spacecr.zip",) and jobs["spacecr"].machine == "spacecr"
    assert jobs["gorf"].zips == ("gorf.zip", "votrsc01.zip")
    assert jobs["ccastles"].zips == ("ccastlesj.zip", "ccastles.zip")
    assert jobs["bublbobl"].zips == ("boblbobl.zip", "bublbobl.zip")
    assert all(j.machine and j.zips for j in jobs.values())


def test_registered_with_dependencies():
    registered = {j.name: j for j in registry.ALL}
    for job in JOBS:
        assert registered[job.name] is job
    assert {"btime", "bnj"} <= {j.name for j in registry.resolve(["bnj"])}


@pytest.mark.parametrize("job", JOBS, ids=lambda j: j.name)
def test_missing_zip_is_a_conversion_error_naming_the_zip(job, paths, log, arena_layout):
    with pytest.raises(ConversionError, match=job.zips[0].replace(".", r"\.")):
        job.convert(_ctx(job, paths, log))


def test_missing_member_names_zip_and_file(paths, log, make_zip):
    make_zip("asteroid.zip", {"other": b""})
    with pytest.raises(ConversionError, match=r"asteroid\.zip.*035145-04e\.ef2"):
        asteroids.JOB.convert(_ctx(asteroids.JOB, paths, log))


def test_wrong_sha1_is_an_error(paths, log, make_zip):
    make_zip("atetris.zip", {"136066-1100.45f": b"x", "136066-1101.35a": b"y"})
    with pytest.raises(ConversionError, match="SHA-1 mismatch"):
        atetris.JOB.convert(_ctx(atetris.JOB, paths, log))


# --- shared helpers ---

def test_prom_level_4bit_weights():
    assert prom_level_4bit(0) == 0
    assert prom_level_4bit(1) == 0x0e and prom_level_4bit(8) == 0x8f
    assert prom_level_4bit(15) == 0x0e + 0x1f + 0x43 + 0x8f


def test_prom_rgb_332_weights():
    assert prom_rgb_332(0) == (0, 0, 0)
    assert prom_rgb_332(0xff) == (0xff, 0xff, 0x47 + 0x97)
    assert prom_rgb_332(0x04)[0] == 0x97 and prom_rgb_332(0x40)[2] == 0x47


def test_gyruss_palette_as_mame():
    # MAME gyruss palette: 1k/470/220 and 470/220 ohm, both with a 470 ohm pulldown
    assert gyruss._prom_rgb(0x07) == (255, 0, 0) and gyruss._prom_rgb(0x38) == (0, 255, 0)
    assert gyruss._prom_rgb(0x40) == (0, 0, 79) and gyruss._prom_rgb(0xc0) == (0, 0, 247)


def test_gyruss_gfx_decoders():
    # native x -> panel row, native y -> panel pixel; cells decode back to the pens
    data = bytearray(0x2000)
    data[0] = 0x40  # bit offset 1: plane {0} of MAME's {4, 0} -> pen 2 at x 1, y 0
    tiles = gyruss._decode_tiles(data)
    assert len(tiles) == 512 and len(tiles[0]) == 8 and len(tiles[0][0]) == 8
    assert tiles[0][1][0] == 2 and tiles[0][0][1] == 0
    assert cell_words(tiles[0], 2) == [0, 2, 0, 0, 0, 0, 0, 0]
    sprites = bytearray(0x8000)
    sprites[0x10] = 0x40  # second element, x 1 y 0, plane {0}: pen 1
    sprites[0x10 + 33] = 0x80  # x 0 y 9 (yoffs 256 + 8 bits)
    sp = gyruss._decode_sprites(sprites)
    assert len(sp) == 512 and len(sp[0]) == 8 and len(sp[0][0]) == 16
    assert sp[256][1][0] == 1 and sp[256][0][9] == 1 and not any(map(any, sp[0]))
    words = cell_words(sp[256], 4)
    assert len(words) == 16 and words[1] == 1 << 4 and words[2] == 1


def test_atari_line_buffer_sizes():
    # 1024 lines of 16 + 2 * 2 bytes and 60 strip heads; GO list 1024 lines of 16 + 8 bytes and 8 more
    assert atari._LINE_BUFFER_BYTES == 20600
    assert atari._GO_LIST_BYTES == 24584


def test_atari_convert_vector_checks_sizes(paths, log, make_zip, arena_layout):
    import hashlib
    make_zip("t.zip", {"p": b"\1" * 4, "v": b"\2" * 4})
    sha = {n: hashlib.sha1(d).hexdigest() for n, d in (("p", b"\1" * 4), ("v", b"\2" * 4))}
    job = asteroids.JOB.__class__(name="t", convert=lambda c: None, machine="asteroids", zips=("t.zip",))
    ctx = _ctx(job, paths, log)
    (paths.machines / "asteroids").mkdir(parents=True)
    (paths.src / "machines.h").write_text("")  # the budget check asks the catalog
    with pytest.raises(AssertionError):
        atari.convert_vector(ctx, "t", [("p", sha["p"])], [("v", sha["v"])], "a", "b", program_bytes=5,
                             vector_bytes=4)
    atari.convert_vector(ctx, "t", [("p", sha["p"])], [("v", sha["v"])], "a", "b")
    text = (paths.machines / "asteroids" / "t_rom.h").read_text()
    assert text.startswith("// Generated by romconv/romconv/hw/atari.py; do not edit.\n// a\n")


# --- game logic ---

def test_alibaba_decode_layout_reads_zero_beyond_the_region():
    img = alibaba._decode_layout(b"\xff", 2, 1, 1, 1, [0], [0, 8], [0], 8)
    assert img == [[[1, 0]]]


def test_alibaba_rect_rotation():
    assert alibaba._rotate_cw_rect([[1, 2, 3], [4, 5, 6]]) == [[4, 1], [5, 2], [6, 3]]


def test_alibaba_palette_has_pacman_blue_weights():
    # MAME pacman_palette: blue 470/220 ohm alone, 0x51 + 0xae
    assert alibaba._palette(bytes([0x40, 0x80, 0xc0])) == [
        rgb565_swapped(0, 0, 0x51), rgb565_swapped(0, 0, 0xae), rgb565_swapped(0, 0, 0xff)]


def test_mooncresta_pen_bit0_is_mames_second_gfx_half():
    # MAME gfx1: mcs_b, mcs_d, then mcs_a, mcs_c; the layout lists the first
    # half first, as the high pen bit
    roms = {name: bytes(0x800) for name in ("mcs_a", "mcs_b", "mcs_c", "mcs_d")}
    roms["mcs_a"] = b"\xff" * 0x800
    plane0, plane1 = galaxian._mooncresta_planes(roms.__getitem__)
    assert set(plane0[:0x800]) == {0xff} and not any(plane1)


def test_arkanoid_cells_are_rotated_pixel0_low():
    tile = [[0] * 8 for _ in range(8)]
    tile[0][0] = 5
    tile[7][0] = 3
    # rot_galagino: out[y][x] = tile[7 - x][y]: tile[0][0] lands at out[0][7], tile[7][0] at out[0][0]
    words = cell_words(arkanoid._cell(tile), 3)
    assert words[0] == 5 << 28 | 3
    pens = [[(w >> (4 * x)) & 0xF for x in range(8)] for w in words]
    assert pens == [list(row) for row in arkanoid._cell(tile)]


def test_atetris_tile_words_high_nibble_is_left_pixel():
    assert atetris._tile_words(bytes([0x12, 0x34, 0x56, 0x78])) == [0x87654321]


def test_cavenger_helpers():
    assert cavenger._rev4(0b0001) == 0b1000 and cavenger._rev4(0b0110) == 0b0110
    assert cavenger._bit(0, 3) == 1 and cavenger._bit(8, 3) == 0
    assert cavenger._rows2bpp([[[1, 2, 3, 0]]]) == [1 | 2 << 2 | 3 << 4]


def test_circusc_decode_packed_high_nibble_first():
    assert circusc._decode_packed(bytes([0x12, 0x34]), 0, 4, 1) == [[1, 2, 3, 4]]


def test_gberet_pack_row_and_palette():
    assert gfxutil.step(2, 3, 3) == [2, 5, 8]
    # MAME gberet palette: 1k/470/220 and 470/220 ohm, no pulldown (blue 81, 174)
    assert gberet._palette([0xff, 0x80])== [rgb565_swapped(0xff, 0xff, 0xff), rgb565_swapped(0, 0, 174)]


def test_bublbobl_flip_dedupe():
    tile = [[(x + y) & 15 for x in range(8)] for y in range(8)]
    other = [[(7 - x) & 15 for x in range(8)] for _ in range(8)]
    mirrored = [row[::-1] for row in tile]
    unique, remap = bublbobl._dedupe([tile, mirrored, other, tile])
    assert len(unique) == 3 and remap[0] == remap[3] == 1
    assert remap[1] == 1 | bublbobl._TILE_FLIPX
    assert remap[2] == 2
    assert bublbobl._flip_tile(bublbobl._flip_tile(bublbobl._pack_tile(tile), 1, 1), 1, 1) \
        == bublbobl._pack_tile(tile)


def test_bublbobl_sound_map_is_consistent():
    assert not set(sound_map.STAND_INS) & set(sound_map.EFFECTS)
    assert set(sound_map.STAND_INS.values()) <= set(sound_map.EFFECTS)
    assert not set(sound_map.MUSIC) & sound_map.STOP
    with pytest.raises(TypeError):
        sound_map.MUSIC[1] = 2


def test_bublbobl_decimate_halves_the_rate():
    out = bublbobl._decimate(np.ones(200))
    assert len(out) == 100 and abs(out[50] - 1.0) < 0.01


def test_cbdash_relocate():
    assert cbdash._relocate(0x5FE8) == 0x87CA and cbdash._relocate(0x980C) == 0x88CA + 0x0C
    assert cbdash._relocate(0xD418) == 0xD418 and cbdash._relocate(0x86CA) == 0x86CA
    with pytest.raises(ConversionError, match="outside the rebuilt tune"):
        cbdash._relocate(0x1234)


def test_cbdash_blocks_drop_byte_zero():
    cas = bytes(range(256)) * 3
    assert cbdash._blocks(cas, 1, 2) == cas[1:256] + cas[257:512]


def test_ccastles_sync_check():
    sync = bytearray(256)
    for y in range(24):
        sync[y] |= 1
    for y in (0, 64, 128, 192):
        sync[y] |= 8
    cc = ccastles._check_sync
    cc(sync)
    sync[5] &= ~1
    with pytest.raises(ConversionError, match="sync PROM differs"):
        cc(sync)


def test_elevator_draw_order_layout():
    order = elevator._draw_order(bytes(256))
    assert len(order) == 32 * 4 and set(order) == {0}


def test_elevator_attract_order_check():
    order = [0] * 128
    with pytest.raises(ConversionError, match="attract mode order"):
        elevator._check_draw_order(order)
    order[24:28] = [3, 2, 0, 1]
    elevator._check_draw_order(order)


def test_fantasy_load_checks_size_and_crc(paths, log, make_zip):
    data = b"\x00" * 0x1000
    make_zip("fantasyu.zip", {"ic12.cpu": data})
    ctx = _ctx(fantasy.JOB, paths, log)
    with pytest.raises(ConversionError, match="CRC32"):
        snk6502.load(ctx, fantasy._MANIFEST, "ic12.cpu")
    make_zip("fantasyu.zip", {"ic12.cpu": data[:10]})
    with pytest.raises(ConversionError, match="expected 0x1000 bytes"):
        snk6502.load(ctx, fantasy._MANIFEST, "ic12.cpu")
    assert zlib.crc32(data) != fantasy._MANIFEST["ic12.cpu"][1]


def test_fantasy_sample_must_be_pcm(tmp_path):
    path = tmp_path / "s.zip"
    with zipfile.ZipFile(path, "w") as z:
        z.writestr("a.wav", b"not a wav")
    with zipfile.ZipFile(path) as z:
        with pytest.raises(ConversionError, match="missing b.wav"):
            snk6502.read_sample(z, "b.wav", 6000, "pack.zip")



def test_esb_main_pages_follow_mame_regions():
    from romconv.games import esb
    names = [esb._BANK1[0], *(n for n, _ in esb._BANK2), *(n for n, _ in esb._SLAPSTIC)]
    roms = {n: bytes([i]) * 0x2000 + bytes([0x80 | i]) * 0x2000 for i, n in enumerate(names)}
    pages = esb._main_pages(roms)
    assert len(pages) == 12 and all(len(p) == 0x2000 for p in pages.values())
    assert pages["esb_bank1_0"][0] == 0 and pages["esb_bank1_1"][0] == 0x80        # 101: 0x6000, 0x10000
    assert pages["esb_bank2_0_0"][0] == 1 and pages["esb_bank2_1_0"][0] == 0x81    # 102: 0xa000, 0x1c000
    assert pages["esb_bank2_0_2"][0] == 3 and pages["esb_bank2_1_2"][0] == 0x83    # 104: 0xe000, 0x20000
    assert [pages[f"esb_slap_{n}"][0] for n in range(4)] == [4, 0x84, 5, 0x85]     # 105, 106 halves


def test_digdug_sprite_opaque_is_mames():
    # MAME transpen_mask(color, 0x1f): pens with PROM entry 0x0f are clear
    from romconv.games import digdug

    assert digdug._opaque_masks(bytes([0x0f, 0x00, 0x06, 0x05] + [0x0f, 0x01, 0x0f, 0x05] + [0] * 248))[:3] == [
        0b1110, 0b1010, 0b1111]


def test_bagman_sprites_skip_the_frogger_swap():
    # bagman (Moon Cresta hardware) has no frogger D0/D1 wiring
    from romconv.gfx import sprites

    planes = [bytes([0x01] * 32), bytes(32)]
    assert sprites._galaxian_sprites(planes, 1) == [sprites.parse_sprite_galaxian(*planes)]
    assert sprites._galaxian_sprites(planes, 1) != [sprites._parse_sprite_frogger(*planes)]
