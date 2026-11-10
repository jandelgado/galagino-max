"""Convert MAME set hal21 (HAL21, SNK 1985; romszip/hal21.zip) into galagino
headers (MAME snk/snk.cpp, snk_v.cpp: jcross board, hal21 maps).

Gfx are stored as galagino lines (romconv.hw.snk), as T.N.K III:
  tx chars  uint32_t[8]    8x8   (pen 15 transparent)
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

# MAME ROM_START( hal21 )
_CPU_A = (("p1.1a", "8e4e9c8bc774d7c7c0b68a5fa5cabdc6b5cfa41b"),
          ("p2.2a", "8709455a980931565ccca60162a04c6c3133099b"),
          ("p3.3a", "4b2a65dc18620f7f77532f791212fccfe1f0b245"),
          ("p4.4a", "e1d8e6948578ec9d0b6dc2aff17ad23b8ce46d6a"))
_CPU_B = (("p5.1c", "5e76770a3252d5565a8f11a79ac3a9a6c31a43e2"),
          ("p6.2c", "0aae152947c9c6733b77dd1ac14f2f6d6bfabeaa"),
          ("p7.3c", "b1f7dc535e7670647500391d21dfa971d5e342a2"),
          ("p8.4c", "0e10a3c0f2e2ec284f4e0f1055397a8ccd1ff0f7"),
          ("p9.6c", "0b2db3e14b0401a7914002c6f7c26933a1cba162"))
_SOUND = (("p10.3j", "7b8bcd59d768c4cd226de96895d3b9755bb3ba79"),)
_PROMS = (("3.7k", "94e80ebd574b1580dac4a2aebd57e3e767890c0d"),   # color_prom[i]
          ("2.8k", "cc2cd32f81ed7c1bcdd68e91d00f8081cb706ce7"),   # [i + 0x400]
          ("1.9k", "c88bc9552d57d52fb4b030d118f48fedccf563f4"))   # [i + 0x800]
_TX = (("p12.2d", "d3f9d964263a64aa3648faf5eb2e4fa532ae7852"),)
_BG = (("p11.2b", "1d7557a62adc059fb3fe20a09be18c2f40441581"),)
_SP16 = (("p13.3j", "032eb5771d33defce86e222f3e7aa22bc37db6db"),
         ("p14.3k", "1083bdd3488dfaa5094a2ef52cfc4206f35c9612"),
         ("p15.3l", "f9ce206cab4fad1f6478d731d4b096ec33e7b99f"))

_CPU_A_BYTES = 0x8000  # 0000-7fff
_CPU_B_BYTES = 0xa000  # 0000-9fff
_SOUND_BYTES = 0x4000  # 0000-3fff
_DRAWN = 0x200         # sprites 0x000, bg 0x080, tx 0x180


def _decode_tx(data: bytes) -> list[list[list[int]]]:
    return snk.packed_lsb(data, 8)


def _decode_bg(data: bytes) -> list[list[list[int]]]:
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
    _emit_rom(ctx, "hal21_rom_a.h", "hal21_rom_a", _CPU_A, _CPU_A_BYTES)
    _emit_rom(ctx, "hal21_rom_b.h", "hal21_rom_b", _CPU_B, _CPU_B_BYTES)
    _emit_rom(ctx, "hal21_rom_snd.h", "hal21_rom_snd", _SOUND, _SOUND_BYTES)

    _emit_tiles(ctx, "hal21_chars.h", "hal21_chars", 8, _decode_tx(rom_bytes_all(ctx, _TX)))
    _emit_tiles(ctx, "hal21_bg.h", "hal21_bg", 8, _decode_bg(rom_bytes_all(ctx, _BG)))
    _emit_tiles(ctx, "hal21_sp16.h", "hal21_sp16", 32, _decode_sp16(rom_bytes_all(ctx, _SP16)))

    pal = [rgb565_swapped(*c) for c in snk.palette_rgb(*(ctx.rom(*p) for p in _PROMS))]
    sprite_shadow, bg_shadow = snk.shadows(pal)
    with ctx.header("hal21_cmap.h") as f:
        f.write(banner(__file__))
        emit_compressed(f, "hal21_palette", "unsigned short", "", _DRAWN, pal[:_DRAWN])
        emit_compressed(f, "hal21_sprite_shadow", "unsigned short", "", snk.SPRITE_COLORS, sprite_shadow)
        emit_compressed(f, "hal21_bg_shadow", "unsigned short", "", snk.BG_COLORS, bg_shadow)


JOB = Job(name="hal21", convert=_convert, machine="hal21", zips=("hal21.zip",), plan=True)
