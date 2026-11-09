"""Convert MAME set tnk3b (T.N.K III, Korean 8-way joystick bootleg;
romszip/tnk3.zip, split set) into galagino headers (MAME snk/snk.cpp,
snk_v.cpp).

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

# MAME ROM_START( tnk3b ); bootleg files live in tnk3b/ of the zip
_CPU_A = (("tnk3b/p1a.4e", "5ba944e9508a935f77e1555c6920b0bc638b6423"),
          ("p2.4f", "6a1ba86da4fd75bfb00855db04eac2727ec4159e"),
          ("p3.4h", "dcbc61251c13e11ce3cdd7a5ad200cd2d2758cab"))
_CPU_B = (("p4.2e", "85ba3b157cd6463c92ed831bb48d38f3a16f9537"),
          ("p5.2f", "9c4bb99473c6d9b8ac9086b7364b6278b70757f6"),
          ("p6.2h", "dadf60e33f5dd8108478ca480bcef6b2624cfca8"))
_SOUND = (("p10.6f", "0197feeaf511ac59f3df8195ec57e947fb08e995"),
          ("p11.6d", "7aa73f57ad97445ce5729f05cd8d24973886dbf5"))
_PROMS = (("2.5f", "bb68e96a8fcc754840420952dab961e03bf6acdd"),   # color_prom[i]
          ("1.5g", "e792218ec43dd10473dc020afed8527cf43ea0d0"),   # [i + 0x400]
          ("0.5h", "391c2b8a17ce2e092b46a17fc4170dc1e3bde426"))   # [i + 0x800]
# ROM_RELOADed to 0x4000 in MAME: the second half (char bank) is the same
_TX = (("tnk3b/p14.1e", "446bb929fa19a7ff8b92731f71ab3e3252899f07"),)
_BG = (("p12.3d", "e6b97a63efe58018260ff34f0ea4edc81718cb14"),
       ("p13.3c", "c741dc84b48f830f6d4eaa4476f5c2a391153acc"))
_SP16 = (("p7.7h", "b39c2cc4a58937d89f9b0c9093b9742509db64a3"),
         ("p8.7f", "96182639bb620d9692a4c8266130769c44dd29f8"),
         ("p9.7e", "98e7e9315fe7ccc51151c67dc60a362a1c2d8372"))

_CPU_BYTES = 0xc000    # CPU A, B: 3 x 16 KB at 0000-bfff
_SOUND_BYTES = 0x8000  # sound: 2 x 16 KB at 0000-7fff
_COLORS = 0x400        # palette entries; 0x200-0x3ff are the shadows
_DRAWN = 0x200         # sprites 0x000, bg 0x080, tx 0x180
_SHADOW = 0x200        # shadow_table[i] = i | 0x200
_SPRITE_COLORS = 0x80
_BG_BASE = 0x080
_BG_COLORS = 0x100
_WEIGHTS = (0x0e, 0x1f, 0x43, 0x8f)
# (PROM, bit) per channel bit 0..3, snk_v.cpp tnk3_palette
_RED = ((2, 3), (0, 1), (0, 2), (0, 3))
_GREEN = ((2, 2), (1, 2), (1, 3), (0, 0))
_BLUE = ((2, 0), (2, 1), (1, 0), (1, 1))


def _decode_tx(data: bytes) -> list[list[list[int]]]:
    return snk.packed_lsb(data, 8)


def _decode_bg(data: bytes) -> list[list[list[int]]]:
    return snk.packed_lsb(data, 8)


def _decode_sp16(data: bytes) -> list[list[list[int]]]:
    return snk.sprites_3bpp(data, 16)


def _channel(proms: tuple[bytes, bytes, bytes], i: int, bits) -> int:
    return sum(w for w, (p, b) in zip(_WEIGHTS, bits) if (proms[p][i] >> b) & 1)


def _palette_rgb(p0: bytes, p1: bytes, p2: bytes) -> list[tuple[int, int, int]]:
    """MAME tnk3_palette: 0..255 channels of all 0x400 entries."""
    proms = (p0, p1, p2)
    return [(_channel(proms, i, _RED), _channel(proms, i, _GREEN), _channel(proms, i, _BLUE))
            for i in range(_COLORS)]


def _shadows(pal: list[int]) -> tuple[list[int], list[int]]:
    """Shadow colors (shadow_table[i] = i | 0x200) of the sprite and bg
    colors: what pen 6 turns a sprite or bg pixel into."""
    sprite = pal[_SHADOW:_SHADOW + _SPRITE_COLORS]
    bg = pal[_SHADOW | _BG_BASE:(_SHADOW | _BG_BASE) + _BG_COLORS]
    return sprite, bg


def _emit_rom(ctx: Context, header: str, name: str, entries, size: int) -> None:
    data = rom_bytes_all(ctx, entries)
    if len(data) != size:
        raise ConversionError(f"{name}: {len(data)} bytes, expected {size}")
    with ctx.header(header) as f:
        f.write(banner(__file__))
        emit_plain(f, name, "unsigned char", "", len(data), "  " + hex_block(data))


def _emit_tiles(ctx: Context, header: str, name: str, words: int, tiles) -> None:
    lines = [snk.lines(t, 4) for t in tiles]
    with ctx.header(header) as f:
        f.write(banner(__file__))
        emit_compressed(f, name, "uint32_t", f"[{words}]", len(lines), [w for t in lines for w in t])


def _convert(ctx: Context) -> None:
    _emit_rom(ctx, "tnk3_rom_a.h", "tnk3_rom_a", _CPU_A, _CPU_BYTES)
    _emit_rom(ctx, "tnk3_rom_b.h", "tnk3_rom_b", _CPU_B, _CPU_BYTES)
    _emit_rom(ctx, "tnk3_rom_snd.h", "tnk3_rom_snd", _SOUND, _SOUND_BYTES)

    _emit_tiles(ctx, "tnk3_chars.h", "tnk3_chars", 8, _decode_tx(rom_bytes_all(ctx, _TX)))
    _emit_tiles(ctx, "tnk3_bg.h", "tnk3_bg", 8, _decode_bg(rom_bytes_all(ctx, _BG)))
    _emit_tiles(ctx, "tnk3_sp16.h", "tnk3_sp16", 32, _decode_sp16(rom_bytes_all(ctx, _SP16)))

    pal = [rgb565_swapped(*c) for c in _palette_rgb(*(ctx.rom(*p) for p in _PROMS))]
    sprite_shadow, bg_shadow = _shadows(pal)
    with ctx.header("tnk3_cmap.h") as f:
        f.write(banner(__file__))
        emit_compressed(f, "tnk3_palette", "unsigned short", "", _DRAWN, pal[:_DRAWN])
        emit_compressed(f, "tnk3_sprite_shadow", "unsigned short", "", _SPRITE_COLORS, sprite_shadow)
        emit_compressed(f, "tnk3_bg_shadow", "unsigned short", "", _BG_COLORS, bg_shadow)


JOB = Job(name="tnk3", convert=_convert, machine="tnk3", zips=("tnk3.zip",), plan=True)
