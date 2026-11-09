"""Convert MAME set aso (ASO - Armored Scrum Object; romszip/aso.zip, split
set) into galagino headers (MAME snk/snk.cpp, snk_v.cpp).

Gfx are stored as galagino lines (romconv.hw.snk):
  tx chars  uint32_t[8]    8x8   (pen 15 transparent)
  bg tiles  uint32_t[8]    8x8
  sp16      uint32_t[32]   16x16 3bpp (pen 7 transparent, 6 shadow)
"""
from romconv.core.context import Context
from romconv.core.errors import ConversionError
from romconv.core.job import Job
from romconv.emit.asset import emit_compressed, emit_plain
from romconv.emit.text import hex_block
from romconv.emit.write import banner
from romconv.gfx.color import rgb565_swapped
from romconv.gfx.rom import rom_bytes_all
from romconv.hw import snk

# MAME ROM_START( aso ); parent files at the root of the zip
_CPU_A = (("p1.8d", "5b6af7cf47f5f664df7ddc3615b4da0dea257a05"),
          ("p2.7d", "60138a7dcff8a65a33209619fcb58be313a77511"),
          ("p3.5d", "b5426520eb600d44bc5566d742d7b88194076494"))
_CPU_B = (("p4.3d", "bca2b7f5abec502bde12ce591ee7af1329ce8ce5"),
          ("p5.2d", "0bce5fcb9d05ce77cd8e9ad1cac04ef617928db0"),
          ("p6.1d", "65b15ce9c2e78df79cb603c58639421d29701633"))
_SOUND = (("p7.4f", "fe365d70ead8243374979d2162c395fed9870405"),
          ("p8.3f", "ddf66946be71d2e6ab2cc53150e3b36d45dde2eb"),
          ("p9.2f", "e908e79e27ff892fe75d1ba5cb0bc9dc6b7b4268"))
_PROMS = (("mb7122h.12f", "f61e17c8959f1cd6cc12b38f2fb7c6190ebd0e0c"),   # color_prom[i]
          ("mb7122h.13f", "681726e490872a574dd0295823a44d64ef3a7b45"),   # [i + 0x400]
          ("mb7122h.14f", "c48030cc458f0bebea0ffccf3d3c43260da6a7fb"))   # [i + 0x800]
_TX = (("p14.1h", "e6e4a5aa005e89744c4e2a19a080cf322edc6b52"),)
_BG = (("p10.14h", "4f6ce4c0f2da0d2a711bcbf9aa998b4e31d0d9bf"),)
_SP16 = (("p11.11h", "13b81f006ec587583416c1e7432da4c3f0375924"),
         ("p12.9h", "e84554cae9a768021c3dc7183bc3d28e2dd768ee"),
         ("p13.8h", "28c1069e6c08ecd579f99620c1cb6df01ad1aa74"))

_CPU_BYTES = 0xc000    # CPU A, B and sound: 3 x 16 KB at 0000-bfff
_SP16_HALF = 0x4000    # ROM_LOAD at +0x4000, ROM_CONTINUE at +0
_DRAWN = 0x200         # sprites 0x000, bg 0x080, tx 0x180
_SPRITE_COLORS = 0x80
_BG_COLORS = 0x100


def _decode_tx(data: bytes) -> list[list[list[int]]]:
    return snk.packed_lsb(data, 8)


def _decode_bg(data: bytes) -> list[list[list[int]]]:
    return snk.packed_lsb(data, 8)


def _decode_sp16(data: bytes) -> list[list[list[int]]]:
    return snk.sprites_3bpp(data, 16)


def _sp16_region(files: list[bytes]) -> bytes:
    """The sp16 region as MAME loads it: each file's second half first."""
    return b"".join(f[_SP16_HALF:] + f[:_SP16_HALF] for f in files)


def _emit_rom(ctx: Context, header: str, name: str, entries) -> None:
    data = rom_bytes_all(ctx, entries)
    if len(data) != _CPU_BYTES:
        raise ConversionError(f"{name}: {len(data)} bytes, expected {_CPU_BYTES}")
    with ctx.header(header) as f:
        f.write(banner(__file__))
        emit_plain(f, name, "unsigned char", "", len(data), "  " + hex_block(data))


def _emit_tiles(ctx: Context, header: str, name: str, tiles) -> None:
    lines = [snk.lines(t, 4) for t in tiles]
    with ctx.header(header) as f:
        f.write(banner(__file__))
        emit_compressed(f, name, "uint32_t", "[8]", len(lines), [w for t in lines for w in t])


def _convert(ctx: Context) -> None:
    _emit_rom(ctx, "aso_rom_a.h", "aso_rom_a", _CPU_A)
    _emit_rom(ctx, "aso_rom_b.h", "aso_rom_b", _CPU_B)
    _emit_rom(ctx, "aso_rom_snd.h", "aso_rom_snd", _SOUND)

    _emit_tiles(ctx, "aso_chars.h", "aso_chars", _decode_tx(rom_bytes_all(ctx, _TX)))
    _emit_tiles(ctx, "aso_bg.h", "aso_bg", _decode_bg(rom_bytes_all(ctx, _BG)))

    sprites = [snk.lines(t, 4) for t in _decode_sp16(_sp16_region([ctx.rom(*e) for e in _SP16]))]
    with ctx.header("aso_sp16.h", plan=False) as f:
        f.write(banner(__file__))
        # PLAIN: 128 KB, larger than any Arena block; read per visible line
        body = ",\n".join("  {" + ",".join("0x%08x" % v for v in s) + "}" for s in sprites)
        emit_plain(f, "aso_sp16", "uint32_t", "[32]", len(sprites), body)

    pal = [rgb565_swapped(*c) for c in snk.palette_rgb(*(ctx.rom(*p) for p in _PROMS))]
    sprite_shadow, bg_shadow = snk.shadows(pal)
    with ctx.header("aso_cmap.h") as f:
        f.write(banner(__file__))
        emit_compressed(f, "aso_palette", "unsigned short", "", _DRAWN, pal[:_DRAWN])
        emit_compressed(f, "aso_sprite_shadow", "unsigned short", "", _SPRITE_COLORS, sprite_shadow)
        emit_compressed(f, "aso_bg_shadow", "unsigned short", "", _BG_COLORS, bg_shadow)


JOB = Job(name="aso", convert=_convert, machine="aso", zips=("aso.zip",), plan=True)
