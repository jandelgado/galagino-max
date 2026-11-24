from romconv.core.context import Context
from romconv.emit.asset import emit_compressed
from romconv.gfx.color import prom_rgb_332_resnet, rgb565_swapped

# (pengo.zip name, name in older MAME sets, SHA-1)
_PALETTE_ROM = ("pr1633.ic78", "pr1633.78", "680eab0e1204c9b74adc11588461651b474021bb")
_LOOKUP_ROM = ("pr1634.ic88", "pr1634.88", "3fcd66610fcaee814953a115bf5e04788923181f")
_COLORS = 32
_PEN_COUNT = 4
_BANKS = 2
_GROUPS = 256
_BANK1_OFFSET = 0x10  # color index offset when the game selects palette bank 1 (I/O 0x9042)


def _colormap(palette_prom: bytes, lookup_prom: bytes) -> list[int]:
    """MAME pacman_palette: [palette bank][group][pen] RGB565. Every pen comes
    from the lookup PROM (pen 0 too: the tiles are opaque), bank 1 uses
    colors 16-31."""
    base = [rgb565_swapped(*prom_rgb_332_resnet(c)) for c in palette_prom[:_COLORS]]
    flat = []
    for bank in range(_BANKS):
        offset = _BANK1_OFFSET if bank == 1 else 0
        for entry in lookup_prom[:_GROUPS * _PEN_COUNT]:
            flat.append(base[offset | (entry & 0x0f)])
    return flat


def convert_colormap(ctx: Context) -> None:
    flat = _colormap(ctx.rom(_PALETTE_ROM[:2], _PALETTE_ROM[2]), ctx.rom(_LOOKUP_ROM[:2], _LOOKUP_ROM[2]))

    with ctx.header("pengo_colormap.h") as f:
        f.write("// Colormap pre-calcolata di Pengo\n")
        f.write("#pragma once\n#include <stdint.h>\n\n")

        f.write("// Colormap finale [palette_bank][group_index][pen] -> [2][256][4]\n")
        f.write("// Questa tabella contiene già i colori finali in RGB565 Little Endian.\n")
        emit_compressed(f, "pengo_colormap", "unsigned short", "[256][4]", _BANKS, flat)
