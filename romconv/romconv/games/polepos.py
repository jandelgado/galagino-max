# Pole Position (Namco 1982), MAME namco/polepos.cpp ROM_START( polepos ), files of
# romszip/polepos.zip. Z80 + two Z8002; the 54xx program comes from the namco54 job.
#
# Z8002 ROMs: ROM_LOAD16_BYTE pairs, the even file holds the high byte of each word (the
# Z8002 is big endian). Emitted as words as the CPU reads them; the machine maps them
# little-endian in its page table. Each region is 0x8000 bytes with ROMREGION_ERASE00: only
# the 0x4000 bytes of ROM are emitted, the machine maps 0x4000-0x7fff to zeros.
#
# Video (MAME namco/polepos_v.cpp): alpha and background chars as 2bpp cells, sprites
# 16x16 / 32x32 as 4bpp cells (the big sprite region ends in zeros, trimmed: the machine
# draws a missing code as pen 0), road and scaling ROMs as bytes, and the colour PROMs
# folded into RGB565 lookups per layer and 128V half (polepos_palette).
from romconv.core.context import Context
from romconv.core.job import Job
from romconv.emit.asset import emit_compressed, emit_plain
from romconv.emit.text import hex_block
from romconv.gfx.cells import emit_cells
from romconv.gfx.color import rgb565_swapped
from romconv.gfx.gfxutil import mame_decode, step
from romconv.gfx.wavetable import wavetable
from romconv.plan.budget import log_sizes

_SPRITE_PENS = 16
_CLEAR = 15                      # lookup nibble of a transparent pen (alpha, sprites)
_ALPHA_BASE = (0x20, 0x60)       # palette base per 128V half
_SPRITE_BASE = (0x10, 0x50)
_ROAD_BASE = 0x40


def _words(hi: bytes, lo: bytes) -> list[int]:
    """Big-endian words from the even (high byte) and odd (low byte) ROM files."""
    return [h << 8 | l for h, l in zip(hi, lo)]


def _level(nibble: int) -> int:
    """Gun level of a palette PROM nibble: 2.2k, 1k, 470, 220 ohm."""
    weights = (0x0e, 0x1f, 0x43, 0x8f)
    return sum(w for b, w in enumerate(weights) if nibble >> b & 1)


def _chars(data: bytes) -> list[list[list[int]]]:
    """charlayout_2bpp: planes { 0, 4 }, x 0-3 then 64-67."""
    xoffs = step(0, 1, 4) + step(64, 1, 4)
    return mame_decode(data, 8, 8, (0, 4), xoffs, step(0, 8, 8), 128, len(data) // 16)


def _sprites(data: bytes, size: int) -> list[list[list[int]]]:
    """smallspritelayout (16) / bigspritelayout (32): planes { 0, 4, half, half + 4 }, x in
    groups of 4 every 8 bits, a row every 2 * size bits."""
    half = len(data) * 4
    xoffs = [g * 8 + k for g in range(size // 4) for k in range(4)]
    row = 2 * size
    return mame_decode(data, size, size, (0, 4, half, half + 4), xoffs, step(0, row, size), row * size,
                       half // (row * size))


def _trim(tiles: list[list[list[int]]]) -> list[list[list[int]]]:
    """Drops trailing all-zero elements."""
    n = len(tiles)
    while n and not any(any(r) for r in tiles[n - 1]):
        n -= 1
    return tiles[:n]


def _color_tables(proms: bytes) -> dict[str, list[int]]:
    """MAME polepos_palette folded into RGB565 per layer. alpha [half][64 colors x 4 pens],
    background [64 x 4], sprite [half][64 x 16], road [16 x 64], opaque: pen masks of the 64
    alpha then the 64 sprite colours, vpos: the 12 bit vertical position modifiers."""
    p = [v & 0x0f for v in proms]
    palette = [rgb565_swapped(_level(p[i]), _level(p[0x100 + i]), _level(p[0x200 + i])) for i in range(128)]

    def lookup(base: int, n: int, bases: tuple[int, ...]) -> list[int]:
        return [palette[b + p[base + i]] for b in bases for i in range(n)]   # clear pens: never drawn

    def opaque(base: int, colors: int, pens: int) -> list[int]:
        return [sum(1 << k for k in range(pens) if p[base + c * pens + k] != _CLEAR)
                for c in range(colors)]

    return {
        "palette": palette,
        "alpha": lookup(0x300, 256, _ALPHA_BASE),
        "background": [palette[p[0x400 + i]] for i in range(256)],
        "sprite": lookup(0xc00, 1024, _SPRITE_BASE),
        "road": [palette[_ROAD_BASE + p[0x800 + i]] for i in range(1024)],
        "opaque": opaque(0x300, 64, 4) + opaque(0xc00, 64, _SPRITE_PENS),
        "vpos": [p[0x500 + i] | p[0x600 + i] << 4 | p[0x700 + i] << 8 for i in range(256)],
    }


def _convert(ctx: Context) -> None:
    z80 = (ctx.rom("pp3_9.6h", "88a1d4eefacbcf7d0e59edc0110edf225cad15c4") +
           ctx.rom("pp1_10b.5h", "460326a6cea201db2df813013c95562a222ea95d"))
    sub1 = _words(ctx.rom("pp3_2.8l", "92424c1042f520af115fb271fc11f4914a346ae2"),
                  ctx.rom("pp3_1.8m", "69f3e2e871f1cdc1efee91688acad4417683474d"))
    sub2 = _words(ctx.rom("pp3_6.4l", "41745f5b6b0af2cb1ee80843194c070eac9e74e7"),
                  ctx.rom("pp3_5.4m", "d5fd657a9197f1751f6fca430d3ef18d37ed774e"))

    with ctx.header("polepos_rom_z80.h") as f:
        emit_compressed(f, "polepos_rom_z80", "unsigned char", "", len(z80), list(z80))
    for name, words in (("polepos_rom_sub1", sub1), ("polepos_rom_sub2", sub2)):
        with ctx.header(f"{name}.h") as f:
            emit_compressed(f, name, "unsigned short", "", len(words), words)
    sizes = {"z80": len(z80), "sub1": 2 * len(sub1), "sub2": 2 * len(sub2)}

    alpha = ctx.rom("pp3_28.1f", "869a7389a684ccedd14868fb03400b1f8088acca")
    background = ctx.rom("pp1_29.1e", "af1aa2199fcf73a3afbe760857ff117865350954")
    small = (ctx.rom("pp3_25.1n", "ea4a58fcc1d829ad0efa13a02f90fadc61e6e0bc") +
             ctx.rom("pp3_26.1m", "468319469bde6b7dc0cf8244299d8dc927059b2d"))
    pad = bytes(0x2000)   # gfx4 is 0x10000: each half ends in 0x2000 zeros
    big = (ctx.rom("pp1_17.5n", "0938f5f9f5cc6d7c1096c569449db78dbc42da01") +
           ctx.rom("pp1_19.4n", "8f830549a629b019125e59801e5027e4e4b3c0f2") +
           ctx.rom("pp1_21.3n", "b56d84e5e5e0ddeb0e71851ba66e5fa1b1409551") + pad +
           ctx.rom("pp1_18.5m", "b26d505266ccf23bfd867f881756c3251c80f57b") +
           ctx.rom("pp1_20.4m", "af7be549c5fa47551a8dca4c0a531552147fa50f") +
           ctx.rom("pp1_22.3m", "1d88a3069e9b15febd2835dd63e5511b3b2a6b45") + pad)
    with ctx.header("polepos_gfx.h") as f:
        sizes["alpha"] = emit_cells(f, "polepos_alpha_tiles", _chars(alpha), 2, plan=False)
        sizes["background"] = emit_cells(f, "polepos_bg_tiles", _chars(background), 2, plan=False)
        sizes["sprites16"] = emit_cells(f, "polepos_sprites16", _sprites(small, 16), 4, plan=False)
        sizes["sprites32"] = emit_cells(f, "polepos_sprites32", _trim(_sprites(big, 32)), 4, plan=False)

    # road control, road bits 1, road bits 2 (MAME gfx5); vertical sprite scaling (gfx6)
    road = (ctx.rom("pp1_30.3a", "9cc26c6d3604c0f60d716f86e67e9d9c0487f87d") +
            ctx.rom("pp1_31.2a", "90113ff0c93ed86d95067290088705bb5e6608d1") +
            ctx.rom("pp1_32.1a", "f377d053821c74aee93ebcd30a4d43e6156f3cfe"))
    scale = ctx.rom("pp1_27.1l", "f7a59970831cdaaa7bf59c2221a38e4746c54244")
    with ctx.header("polepos_road.h") as f:
        emit_compressed(f, "polepos_road", "unsigned char", "", len(road), list(road), plan=False)
        emit_compressed(f, "polepos_scale", "unsigned char", "", len(scale), list(scale), plan=False)
    sizes["road"], sizes["scale"] = len(road), len(scale)

    proms = bytearray(0x1000)
    for ofs, name, sha1 in ((0x000, "pp1-7.8l", "e1f3cb10a03d23f8c1d422acf271dba4e7b98cb1"),
                            (0x100, "pp1-8.9l", "956ac5117c1e310f554ac705aa2dc24a796c36a5"),
                            (0x200, "pp1-9.10l", "d1860105bf91297533ccc4aa6775987df198d0fa"),
                            (0x300, "pp2-10.2h", "e8bf1db5c1fb04a35763099965cf5c588240bde5"),
                            (0x400, "pp1-11.4d", "d330b1e5ebccf5bbefcf71486fd80d816de38196"),
                            (0x500, "pp1-15.9a", "682b7dd22e51d5db52c0804b7e27e47641dfa6bd"),
                            (0x600, "pp1-16.10a", "c7030d8b64b80e107c446f6fbdd63f560c0a91c0"),
                            (0x700, "pp1-17.11a", "b8f17758f114f5e247b65b3f2922ca2660757e66"),
                            (0x800, "pp1-12.3c", "ba2407f6eff124e881b354f13205a4c058b7cf60"),
                            (0xc00, "pp3-6.6m", "453fbdfd053c2a026cd41b57d0a71754b69a15da")):
        rom = ctx.rom(name, sha1)
        proms[ofs:ofs + len(rom)] = rom
    tables = _color_tables(bytes(proms))
    with ctx.header("polepos_colors.h") as f:
        for name, symbol in (("alpha", "polepos_alpha_colors"), ("background", "polepos_bg_colors"),
                             ("sprite", "polepos_sprite_colors"), ("road", "polepos_road_colors"),
                             ("opaque", "polepos_opaque"), ("vpos", "polepos_vpos")):
            values = tables[name]
            emit_compressed(f, symbol, "unsigned short", "", len(values), values, plan=False)
            sizes[symbol] = 2 * len(values)

    # sound: WSG waves; engine samples (8 volume slots of 0x800) and 52xx voice samples, read
    # as bytes at most every 24 kHz sample: PLAIN
    wavetable(ctx, "polepos_wavetable", ["pp1-5.3b"], "polepos_wavetable.h")
    engine = (ctx.rom("pp1_15.6a", "c07e77a050200d6fe9952031f971ca35f4d15ff8") +
              ctx.rom("pp1_16.5a", "3818dc94c60cd78c4212ab7a4367cf3d98166ee6"))
    voice = (ctx.rom("pp2_11.2e", "52342572940489175607bbf5b6cfd05ee9b0f004") +
             ctx.rom("pp2_12.2f", "101d9da28333ca290b0235eefb5ec9b094e1736e") +
             ctx.rom("pp2_13.1e", "7e94f5b6ee32f6af37df54cfb72d96f9b543f9e2"))
    with ctx.header("polepos_sound_roms.h") as f:
        emit_plain(f, "polepos_engine", "unsigned char", "", len(engine), "  " + hex_block(engine), plan=False)
        emit_plain(f, "polepos_voice", "unsigned char", "", len(voice), "  " + hex_block(voice), plan=False)

    log_sizes(ctx, sizes)


# namco54_rom.h comes from the namco54 job
JOB = Job(name="polepos", convert=_convert, machine="polepos", zips=("polepos.zip",), deps=("namco54",))
