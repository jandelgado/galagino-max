"""Convert MAME set vangrd2 (Vanguard II, SNK 1984; romszip/vangrd2.zip) into
galagino headers (MAME snk/snk.cpp, snk_v.cpp: marvins board, madcrash maps).

Gfx are stored as galagino lines (romconv.hw.snk), as T.N.K III:
  tx chars  uint32_t[8]    8x8   (pen 15 transparent)
  fg tiles  uint32_t[8]    8x8   (pen 15 transparent)
  bg tiles  uint32_t[8]    8x8
  sp16      uint32_t[32]   16x16 3bpp (pen 7 transparent, 6 shadow)
"""
from romconv.core.context import Context
from romconv.core.errors import ConversionError
from romconv.core.job import Job
from romconv.emit.asset import emit_compressed
from romconv.emit.write import banner
from romconv.gfx.color import rgb565_swapped
from romconv.gfx.rom import rom_bytes_all
from romconv.hw import snk

# MAME ROM_START( vangrd2 ), in region order
_CPU_A = (("p1.9a", "5a737e0f0aa1a3a5296d1e1fec13b34aee970609"),
          ("p3.11a", "b0ef7494888804ab5b4002730fb0232a7fd6797b"),
          ("p2.12a", "eccc85191d678a0115a113002a43203afd857a5b"),
          ("p4.14a", "8007efb4ad948c8768e474fc77134f3ce52da1d2"))
_CPU_B = (("p5.4a", "12d45ff147f3ea9c9e898c3831874cd7c1a071b7"),
          ("p6.6a", "1c66f327d8e94dc6ac386e11fcc5eb17c9081434"),
          ("p7.7a", "56c464bd055125ffc2da02d70137aa5efe5cd8f6"))
_SOUND = (("p8.6a", "4e659ac7e3ebaf85bc3ce5c9946fcf0af23083b4"),
          ("p9.8a", "b99ad1c2a79df50b0a60fdd43ca466f6cb38445b"))
_PROMS = (("mb7054.3j", "766f1a0dd462eba64546c514004e6542e200d7c3"),   # color_prom[i]
          ("mb7054.4j", "109a63c8c44608a8ad9183e7b5d269765cc5f067"),   # [i + 0x400]
          ("mb7054.5j", "1956377c799e0bbd127bf4fae016adc148efe007"))   # [i + 0x800]
_TX = (("p15.1e", "4c9aa1f8b229410414cd67bac8cb10a14bea12f4"),)
_FG = (("p13.1a", "5042edc80b58f77b3576b5e6eb8c6460c8a35494"),)
_BG = (("p14", "d52670ec50b1a07d6c2c537f67922063deacdeea"),)
_SP16 = (("p10.4kl", "4eb152fdf39cb0024f71d5bdf1bfc79c2b8c2329"),
         ("p11.3kl", "a2fcc3d24d0d3c7cc601620ae7a709f46b613c0f"),
         ("p12.1kl", "d5ea9be2c1776b11abc77c944a653eeb73b27fc8"))

_CPU_A_BYTES = 0x8000  # 0000-7fff
_CPU_B_BYTES = 0x6000  # 0000-5fff (6000-9fff read 0)
_SOUND_BYTES = 0x4000  # 0000-3fff
_DRAWN = 0x200         # sprites 0x000, fg 0x080, bg 0x100, tx 0x180


def _decode_tiles(data: bytes) -> list[list[list[int]]]:
    return snk.packed_lsb(data, 8)


def _decode_sp16(data: bytes) -> list[list[list[int]]]:
    return snk.sprites_3bpp(data, 16)


def _emit_rom(ctx: Context, header: str, name: str, entries, size: int) -> None:
    data = rom_bytes_all(ctx, entries)
    if len(data) != size:
        raise ConversionError(f"{name}: {len(data)} bytes, expected {size}")
    with ctx.header(header) as f:
        f.write(banner(__file__))
        emit_compressed(f, name, "unsigned char", "", len(data), list(data))


def _emit_tiles(ctx: Context, header: str, name: str, words: int, tiles) -> None:
    lines = [snk.lines(t, 4) for t in tiles]
    with ctx.header(header) as f:
        f.write(banner(__file__))
        emit_compressed(f, name, "uint32_t", f"[{words}]", len(lines), [w for t in lines for w in t])


def _convert(ctx: Context) -> None:
    _emit_rom(ctx, "vangrd2_rom_a.h", "vangrd2_rom_a", _CPU_A, _CPU_A_BYTES)
    _emit_rom(ctx, "vangrd2_rom_b.h", "vangrd2_rom_b", _CPU_B, _CPU_B_BYTES)
    _emit_rom(ctx, "vangrd2_rom_snd.h", "vangrd2_rom_snd", _SOUND, _SOUND_BYTES)

    _emit_tiles(ctx, "vangrd2_chars.h", "vangrd2_chars", 8, _decode_tiles(rom_bytes_all(ctx, _TX)))
    _emit_tiles(ctx, "vangrd2_fg.h", "vangrd2_fg", 8, _decode_tiles(rom_bytes_all(ctx, _FG)))
    _emit_tiles(ctx, "vangrd2_bg.h", "vangrd2_bg", 8, _decode_tiles(rom_bytes_all(ctx, _BG)))
    _emit_tiles(ctx, "vangrd2_sp16.h", "vangrd2_sp16", 32, _decode_sp16(rom_bytes_all(ctx, _SP16)))

    # bg_shadow covers 0x080-0x17f: fg and bg colors here
    pal = [rgb565_swapped(*c) for c in snk.palette_rgb(*(ctx.rom(*p) for p in _PROMS))]
    sprite_shadow, bg_shadow = snk.shadows(pal)
    with ctx.header("vangrd2_cmap.h") as f:
        f.write(banner(__file__))
        emit_compressed(f, "vangrd2_palette", "unsigned short", "", _DRAWN, pal[:_DRAWN])
        emit_compressed(f, "vangrd2_sprite_shadow", "unsigned short", "", snk.SPRITE_COLORS, sprite_shadow)
        emit_compressed(f, "vangrd2_bg_shadow", "unsigned short", "", snk.BG_COLORS, bg_shadow)


JOB = Job(name="vangrd2", convert=_convert, machine="vangrd2", zips=("vangrd2.zip",), plan=True)
