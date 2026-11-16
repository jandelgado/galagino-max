"""Convert the MAME solomon ROM set into galagino headers (MAME tecmo/solomon.cpp)."""
from romconv.core.context import Context
from romconv.core.job import Job
from romconv.emit.asset import emit_plain
from romconv.emit.write import write_asset, write_bytes
from romconv.gfx.cells import emit_cells
from romconv.gfx.gfxutil import mame_decode, step
from romconv.gfx.rom import rom_bytes, rom_bytes_all


# MAME ROM_START( solomon )
_MAIN_0000 = ("6.3f", "b911aa157ad94aa539dbe329a197d8902860c809")
_MAIN_4000_8000 = ("7.3h", "3b6a8dde72cddf95438539c5dc4622c95f932a04")
_MAIN_F000 = ("8.3jk", "101acaa19b779cb8b4fffddbe63fe011c7d4b6e9")
_AUDIO = ("1.3jk", "713036c0a80b623086aa674bb5f8a135b6fedb01")
_FG = (("12.3t", "27302898c64330870c47025e61bd5acbd9483865"),
      ("11.3r", "2e070c0fd5b9d7eb9b7e0d53f25b1a5063ef3095"))
_BG = (("10.3p", "8cc87ab8faacdb1973791d207bb25ea9b444b66d"),
      ("9.3m", "0fc3b4a0bd2b17b79e2d1f7d4fe445c09ce4e730"))
_SPRITES = (("2.5lm", "8e7a78186473a6b5c42577ac9e4591ee2d1151f2"),
           ("3.6lm", "8eaf3150568c407bd8dc1cdf874b8417e5cca3d2"),
           ("4.7lm", "e29ffb9fcff50ce982d5e502e10a8e29a4c47390"),
           ("5.8lm", "1c7a01dab056ec7d787a6f55772b9fa6fe67305a"))

_HALF = 0x4000
_HIGH_ROM = 0x1000  # 8.3jk bytes mapped at f000


def _main_image(ctx):
    # 0000-3fff 6.3f; 7.3h first half -> 8000, ROM_CONTINUE -> 4000;
    # 8.3jk first 0x1000 -> f000 (ROM_IGNORE), stored at image offset c000
    h = rom_bytes(ctx, _MAIN_4000_8000)
    return rom_bytes(ctx, _MAIN_0000) + h[_HALF:] + h[:_HALF] + rom_bytes(ctx, _MAIN_F000)[:_HIGH_ROM]


def _decode_tiles(rom):
    # gfx_8x8x4_packed_msb
    return mame_decode(rom, 8, 8, step(0, 1, 4), step(0, 4, 8), step(0, 32, 8), 256, 2048)


def _decode_sprites(rom):
    # spritelayout: bitplanes 512 * 32 * 8 bits apart, plane 0 = MSB
    planes = step(0, 512 * 32 * 8, 4)
    xoffs = step(0, 1, 8) + step(64, 1, 8)
    yoffs = step(0, 8, 8) + step(128, 8, 8)
    return mame_decode(rom, 16, 16, planes, xoffs, yoffs, 256, 512)


def _bytes_body(data):
    return ",\n".join("  " + ",".join(f"0x{b:02x}" for b in data[i:i + 16])
                      for i in range(0, len(data), 16))


def _convert(ctx: Context) -> None:
    rom = _main_image(ctx)
    audio = rom_bytes(ctx, _AUDIO)
    fg = _decode_tiles(rom_bytes_all(ctx, _FG))
    bg = _decode_tiles(rom_bytes_all(ctx, _BG))
    sprites = _decode_sprites(rom_bytes_all(ctx, _SPRITES))
    assert len(rom) == 0xd000 and len(audio) == 0x4000

    # flash or Arena block per asset and layout: solomon_arena_plan.h
    write_asset(ctx, "solomon_main_rom.h", "main Z80 0000-bfff, f000-ffff at offset c000",
                lambda f: emit_plain(f, "solomon_main_rom", "unsigned char", "", len(rom), _bytes_body(rom)),
                __file__)
    write_asset(ctx, "solomon_sprites.h", "512 sprites 16x16 4 bpp cells",
                lambda f: emit_cells(f, "solomon_sprites", sprites, 4, plain=True), __file__)
    write_bytes(ctx, "solomon_audio_rom.h", "solomon_audio_rom", audio, "sound Z80 0000-3fff", __file__)
    write_asset(ctx, "solomon_fg_tiles.h", "2048 fg chars 8x8 4 bpp cells",
                lambda f: emit_cells(f, "solomon_fg_tiles", fg, 4), __file__)
    write_asset(ctx, "solomon_bg_tiles.h", "2048 bg chars 8x8 4 bpp cells",
                lambda f: emit_cells(f, "solomon_bg_tiles", bg, 4), __file__)



JOB = Job(name="solomon", convert=_convert, machine="solomon", zips=("solomon.zip",), plan=True)
