from romconv.core.context import Context
from romconv.core.job import Job
from romconv.gfx import cmap
from romconv.gfx.rom import emit_rom
from romconv.gfx.sprites import spritemap
from romconv.gfx.tiles import charmap_bagman
from romconv.hw.galaxian import palette


# pen bit 0, pen bit 1: MAME's gfx1 is .9 then .7, the first half the high bit
_GFX = ("bagmanm2.7", "bagmanm2.9")


def _convert(ctx: Context) -> None:
    emit_rom(ctx, "bagman_rom_cpu", ["bagmanm2.1", "bagmanm2.2", "bagmanm2.3"], "bagman_rom.h", compress=True)
    charmap_bagman(ctx, "bagman_tilemap", _GFX, "bagman_tilemap.h", compress=True)
    spritemap(ctx, "bagman_sprites", "bagman", _GFX, "bagman_spritemap.h", compress=True)
    cmap.dump_palette(ctx, "bagman_colormap", "bagman_cmap.h", palette(ctx.rom("bagmanmc.clr")))


JOB = Job(name="bagman", convert=_convert, machine="bagman", zips=("bagmanm2.zip",))
