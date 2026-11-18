"""Convert MAME set gunsmoke (World, GSE_03; romszip/gunsmoke.zip) into galagino headers
(MAME capcom/gunsmoke.cpp).

Gfx are cells turned to galagino's ROT270 panel (rot_ccw): chars 8x8 2bpp, sprites 16x16
4bpp, bg tiles 32x32 4bpp (tile and sprite layouts shared with 1943, hw/capcom.py; chars run x and y backwards).
"""
from collections.abc import Sequence
from types import MappingProxyType

from romconv.core.context import Context
from romconv.core.errors import ConversionError
from romconv.core.job import Job
from romconv.emit.asset import emit_compressed, emit_plain
from romconv.emit.text import hex_block
from romconv.emit.write import banner
from romconv.gfx.cells import emit_cells
from romconv.gfx.color import rgb565_swapped
from romconv.gfx.gfxutil import mame_decode, rot_ccw, step
from romconv.gfx.rom import rom_bytes_all
from romconv.hw.capcom import decode_sprites, decode_tiles

_MAIN = (("09n_gs03.bin", "3e2a52d476298b7252f0adaefdb42090351e921c"),
         ("10n_gs04.bin", "149274c2ed1526ca1f419fdf8a24059ff138f7f2"),
         ("12n_gs05.bin", "5b689bca1e76d803b4cae22feaa7744fa528e93f"))
_CHUNK = 0x8000  # fixed 0000-7fff, then two 32 KB files = banked pages 0-1 and 2-3
_SOUND = (("14h_gs02.bin", "c76c471f694b76015370f0eacf5350e652f526ff"),)
_CHARS = (("11f_gs01.bin", "eb3fc62644cc5b5a2b9cbe67c393d4a0e2a59ca9"),)
_TILES = (("06c_gs13.bin", "d192ec176425327ca4b7e25fc8432fc47837ba29"),  # planes 2-3
          ("05c_gs12.bin", "3b4a9b6f9e57ecfb4ab9734379bd0ee765fd6daa"),
          ("04c_gs11.bin", "cf6931653cebd051564bed8121ab8713a55095c5"),
          ("02c_gs10.bin", "54eda52d6fce58771c0adfe2c88292a41d5a9b99"),
          ("06a_gs09.bin", "4190c0adbecc57b92f4d002e121acb77e8c5d8d8"),  # planes 0-1
          ("05a_gs08.bin", "d10068addf30322424a85bbc6382cb762ae3fbe2"),
          ("04a_gs07.bin", "8615e62bc57b40d082f6ca211d64f22185bed1fd"),
          ("02a_gs06.bin", "fe501f3a5e9ce9e82e9708f1cd297f4c94ef0f81"))
_SPRITES = (("06n_gs22.bin", "920505dd4c63b177918feb4e54cca8a7948ec9d9"),  # planes 2-3
            ("04n_gs21.bin", "c7bf2bf49c53feddf8f30b4001dc2d59b52b1c28"),
            ("03n_gs20.bin", "1c5af5884a23112dbc36579515d1cb497992da2f"),
            ("01n_gs19.bin", "cb3a2729782cf2855558d081fe92d28366228b8e"),
            ("06l_gs18.bin", "e9eb9dfa7d53aa7b728150f91d05bfc3bf6f1e75"),  # planes 0-1
            ("04l_gs17.bin", "0341b8a79be1d71a57d0d76ed890e15f9f92259e"),
            ("03l_gs16.bin", "436c566b76f632242448671e3b6319f7d9f65322"),
            ("01l_gs15.bin", "dd06c333c2ea097e25185a1423cd61e1b7afc42b"))
_TILEMAP = (("11c_gs14.bin", "24a98fdeedeeaf1035b4af52d5a8dd5e47a5e62d"),)  # 2 bytes per tile
_PROMS = MappingProxyType({
    "red": ("03b_g-01.bin", "8a3f98304aedf3aba1c08b615bf457752a480edc"),
    "green": ("04b_g-02.bin", "5bd88a35898a2d973045bdde8311aac3a12826de"),
    "blue": ("05b_g-03.bin", "e408e391f49ed0c7b9e16479fea44b809440fefc"),
    "char_lut": ("09d_g-04.bin", "7b727a6200c088538180758320ede84aa7e5b96d"),
    "bg_lut": ("14a_g-06.bin", "fed3b81b56aab2ed0a21ed1fcebe3f1ae095a13b"),
    "bg_bank": ("15a_g-07.bin", "8ad0fde6a8ef8326d2da4b6dbf3b51f5f6c668c8"),
    "spr_lut": ("09f_g-09.bin", "3f95bdb12391cb9b3673191bda8d09c84b36b4d3"),
    "spr_bank": ("08f_g-08.bin", "90b9191c9f10a153d64055a4238eb6e15b8c12bc"),
})
_CHAR_CLEAR = 0x0f  # configure_groups(gfx0, 0x4f): char lookup 0x0f is transparent


def _decode_chars(data: bytes):
    # charlayout: planes {4, 0}, x { 8+3, 8+2, 8+1, 8+0, 3, 2, 1, 0 }, y { 7*16 .. 0*16 }
    # (1943 runs both forward)
    xoffs = step(8 + 3, -1, 4) + step(3, -1, 4)
    return mame_decode(data, 8, 8, [4, 0], xoffs, step(7 * 16, -16, 8), 128, len(data) // 16)


def _split_main(rom: bytes) -> tuple[bytes, bytes, bytes]:
    if len(rom) != 3 * _CHUNK:
        raise ConversionError("gunsmoke main ROM size")
    return rom[:_CHUNK], rom[_CHUNK:2 * _CHUNK], rom[2 * _CHUNK:]


def _char_ct(lut: Sequence[int]) -> list[int]:
    """128 char pens (32 colors x 4): palette index 0x40 | lookup."""
    return [(lut[i] & 0x0f) | 0x40 for i in range(128)]


def _bg_ct(lut: Sequence[int], bank: Sequence[int]) -> list[int]:
    """256 bg pens (16 colors x 16): lookup | (bank & 3) << 4."""
    return [(lut[i] & 0x0f) | ((bank[i] & 3) << 4) for i in range(256)]


def _spr_ct(lut: Sequence[int], bank: Sequence[int]) -> list[int]:
    """256 sprite pens (16 colors x 16): 0x80 | lookup | (bank & 7) << 4."""
    return [0x80 | (lut[i] & 0x0f) | ((bank[i] & 7) << 4) for i in range(256)]


def _char_pen_masks(lut: Sequence[int]) -> list[int]:
    """Per char color: bit p set when pen p is transparent."""
    return [sum(1 << pen for pen in range(4) if (lut[4 * c + pen] & 0x0f) == _CHAR_CLEAR) for c in range(32)]


def _emit_bytes(f, name: str, data: bytes) -> None:
    emit_plain(f, name, "unsigned char", "", len(data), "  " + hex_block(data))


def _palette_from(r: Sequence[int], g: Sequence[int], b: Sequence[int]) -> list[int]:
    """MAME pal4bit: nibble * 17 per gun."""
    return [rgb565_swapped((r[i] & 15) * 17, (g[i] & 15) * 17, (b[i] & 15) * 17) for i in range(256)]


def _convert(ctx: Context) -> None:
    # main Z80: 0000-7fff fixed, 8000-bfff one of 4 x 16 KB pages; one asset per ROM file so the
    # Arena plan can take a file, the machine picks the page pointer by the bank register
    fixed, p01, p23 = _split_main(rom_bytes_all(ctx, _MAIN))
    with ctx.header("gunsmoke_rom.h") as f:
        f.write(banner(__file__))
        _emit_bytes(f, "gunsmoke_rom_fixed", fixed)
        _emit_bytes(f, "gunsmoke_rom_p01", p01)
        _emit_bytes(f, "gunsmoke_rom_p23", p23)
    with ctx.header("gunsmoke_sound.h") as f:
        f.write(banner(__file__))
        _emit_bytes(f, "gunsmoke_sound", rom_bytes_all(ctx, _SOUND))

    # chars: 1024 x 8x8 2bpp
    chars = [rot_ccw(t) for t in _decode_chars(rom_bytes_all(ctx, _CHARS))]
    with ctx.header("gunsmoke_chars.h") as f:
        f.write(banner(__file__))
        emit_cells(f, "gunsmoke_chars", chars, 2)

    # bg: 512 x 32x32 4bpp
    bg = [rot_ccw(t) for t in decode_tiles(rom_bytes_all(ctx, _TILES))]
    with ctx.header("gunsmoke_bg.h", plan=False) as f:
        f.write(banner(__file__))
        # PLAIN: 256 KB, larger than an Arena block; read per visible line
        emit_cells(f, "gunsmoke_bg", bg, 4, plain=True)

    # sprites: 2048 x 16x16 4bpp
    sprites = [rot_ccw(t) for t in decode_sprites(rom_bytes_all(ctx, _SPRITES))]
    with ctx.header("gunsmoke_sprites.h", plan=False) as f:
        f.write(banner(__file__))
        # PLAIN: 256 KB, larger than an Arena block; read per visible sprite
        emit_cells(f, "gunsmoke_sprites", sprites, 4, plain=True)

    # bg map: byte 0 code, byte 1 attr; index = column * 8 + row
    tilemap = rom_bytes_all(ctx, _TILEMAP)
    with ctx.header("gunsmoke_tilemap.h") as f:
        f.write(banner(__file__))
        emit_compressed(f, "gunsmoke_tilemap", "unsigned char", "", len(tilemap), list(tilemap))

    # colors per layer, RGB565 (byte swapped) per color and pen
    p = {k: ctx.rom(*v) for k, v in _PROMS.items()}
    pal = _palette_from(p["red"], p["green"], p["blue"])
    with ctx.header("gunsmoke_cmap.h") as f:
        f.write(banner(__file__))
        emit_compressed(f, "gunsmoke_cmap_chars", "unsigned short", "[4]", 32,
                        [pal[c] for c in _char_ct(p["char_lut"])])
        emit_compressed(f, "gunsmoke_cmap_bg", "unsigned short", "[16]", 16,
                        [pal[c] for c in _bg_ct(p["bg_lut"], p["bg_bank"])])
        emit_compressed(f, "gunsmoke_cmap_sprites", "unsigned short", "[16]", 16,
                        [pal[c] for c in _spr_ct(p["spr_lut"], p["spr_bank"])])
        # per char color: transparent pens
        emit_compressed(f, "gunsmoke_pen_masks", "unsigned short", "", 32, _char_pen_masks(p["char_lut"]))


JOB = Job(name="gunsmoke", convert=_convert, machine="gunsmoke", zips=("gunsmoke.zip",), plan=True)
