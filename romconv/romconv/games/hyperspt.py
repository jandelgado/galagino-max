"""Convert the MAME hyperspt ROM set into galagino headers (MAME konami/hyperspt.cpp).

Sprites, palette and lookups as Track & Field."""
from romconv.core.context import Context
from romconv.core.job import Job
from romconv.emit.write import write_bytes
from romconv.games.gberet import write_cells
from romconv.games.trackfld import decode_sprites, palette, write_cmap
from romconv.gfx.gfxutil import mame_decode, step
from romconv.gfx.rom import rom_bytes, rom_bytes_all
from romconv.plan.budget import log_sizes

# MAME ROM_START( hyperspt ), SHA1s from mame -listxml hyperspt
_MAIN = (
    ("c01", "cc0719db7e59c72e603ab2ca42565303bc41d281"),
    ("c02", "788d0d3cbbd97fb54eceb3281ccf84a31e5e3e98"),
    ("c03", "0106f94b38ad62e7514e56aab35581968074bbe0"),
    ("c04", "ebf1dd7ba10179c41b42358c45e49424ce8495cd"),
    ("c05", "7d77ab4d75c0bff7ac7372a5ff5fe55839b57d19"),
    ("c06", "daa42a959ea162ca7f098010c85a7453a8805df8"),
)
_SOUND = (
    ("c10", "1e67cac46b6c8a9a0bb1560e135983435520f1fc"),
    ("c09", "d8775ec3b4f12117431a2b7c7eaa038c1255241b"),
)
_SPRITES = (
    ("c14", "0677b4f7196551ebc1bbbecd0e15d79f8e32857d"),
    ("c13", "418fb9a81c0583d0214afb27fea28794563b8460"),
    ("c12", "684b65455217f243b3690822d445efdcb18211bb"),
    ("c11", "c4ea51a6f30d2cd0cd6e22fdadb83d889f2cc471"),
    ("c18", "2e306db101cd4443b0a81cecf817e5ebbdaf1bba"),
    ("c17", "e696e1f9b44aa44360ea9962c4ee9b61db8e53f5"),
    ("c16", "b0e6a056db96027ba0c10d3ee3bfdef145a236e2"),
    ("c15", "9d04dcd1b0354e01773923295bba2602e00467f9"),
)
_TILES = (
    ("c26", "a1dd950c29885f7bb4784fed46810ae47bff87dd"),
    ("c24", "8caebf3788c1fb71c1ba72b0045503d45936d4ce"),
    ("c22", "a458ad79922383f45f6522775e19cf693e226883"),
    ("c20", "f6bcd03c25dea300876ace950f118a971557168f"),
)
_PAL = ("c03_c27.bin", "90746145d9f380c29919edea3ef7a8434c48c9d9")
_SPR_CLUT = ("j12_c28.bin", "79050fbe058c24349927edc7937ec68a77f450f1")
_TILE_CLUT = ("a09_c29.bin", "474f03345847cd9791ff6b7161286bbfef3f990a")
_VLM = ("c08", "8d37818e5a2740c96696f37996f2a3f870386690")


def _decode_tiles(rom):
    # hyperspt_charlayout: planes {half+4, half+0, 4, 0}, 2 columns of 4 px, 16 bytes per char
    half = len(rom) * 4
    return mame_decode(rom, 8, 8, [half + 4, half, 4, 0], step(0, 1, 4) + step(64, 1, 4), step(0, 8, 8),
                       128, half // 128)


def _convert(ctx: Context) -> None:
    main_rom = rom_bytes_all(ctx, _MAIN)
    sound_rom = rom_bytes_all(ctx, _SOUND)
    vlm = rom_bytes(ctx, _VLM)
    tiles = _decode_tiles(rom_bytes_all(ctx, _TILES))
    sprites = decode_sprites(rom_bytes_all(ctx, _SPRITES))

    write_bytes(ctx, "hyperspt_rom_main.h", "hyperspt_rom_main", main_rom,
                "KONAMI-1 6809 ROM 0x4000-0xffff (encrypted opcodes)", __file__)
    write_bytes(ctx, "hyperspt_rom_sound.h", "hyperspt_rom_sound", sound_rom, "Z80 ROM 0x0000-0x3fff",
                __file__)
    write_bytes(ctx, "hyperspt_vlm.h", "hyperspt_vlm", vlm, "VLM5030 speech ROM", __file__)
    tile_size, sprite_size = write_cells(ctx, "hyperspt", tiles, sprites)
    write_cmap(ctx, "hyperspt", "Hyper Sports", palette(rom_bytes(ctx, _PAL)), rom_bytes(ctx, _TILE_CLUT),
               rom_bytes(ctx, _SPR_CLUT), ("a09_c29", "j12_c28"))

    ctx.log.info(f"  tiles {len(tiles)}, sprites {len(sprites)}")
    log_sizes(ctx, {"main": len(main_rom), "sound": len(sound_rom), "vlm": len(vlm),
                    "tilemap": tile_size, "spritemap": sprite_size})


JOB = Job(name="hyperspt", convert=_convert, machine="hyperspt", zips=("hyperspt.zip",), plan=True)
