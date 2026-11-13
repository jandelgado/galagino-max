"""Ms. Pac-Man ROM converter: a bootleg set with a flat program ROM (no decode latch),
Pac-Man format tiles and sprites from the parent set.

Program from mspacmab.zip, else from mspacmbe.zip (encrypted bootleg). The encrypted
set's dump differs from the plain one in one byte at 0x180b (speed-up hack) and in
0x9800-0x9fff, which the host test runs never access."""
from romconv.core.context import Context
from romconv.core.errors import ConversionError
from romconv.core.job import Job
from romconv.emit.asset import emit_compressed
from romconv.gfx.sprites import spritemap
from romconv.gfx.tiles import charmap

_ENCRYPTED_ROM = "2.bin"

# Per zip, in order of preference: program ROMs in address order (four at
# 0x0000, two at 0x8000) with their SHA-1
_PROGRAM_SETS = (
    ("mspacmab.zip", (
        ("boot1", "bc2247ec946b639dd1f00bfc603fa157d0baaa97"),
        ("boot2", "13ea0c343de072508908be885e6a2a217bbb3047"),
        ("boot3", "5ea4d907dbb2690698db72c4e0b5be4d3e9a7786"),
        ("boot4", "3022a408118fa7420060e32a760aeef15b8a96cf"),
        ("boot5", "fed6e9a2b210b07e7189a18574f6b8c4ec5bb49b"),
        ("boot6", "387010a0c76319a1eab61b54c9bcb5c66c4b67a1"),
    )),
    ("mspacmbe.zip", (
        ("boot1", "bc2247ec946b639dd1f00bfc603fa157d0baaa97"),
        (_ENCRYPTED_ROM, "63aa3e6c49d345cccfe87dd3fdcddc75ab4a570d"),
        ("boot3", "5ea4d907dbb2690698db72c4e0b5be4d3e9a7786"),
        ("boot4", "3022a408118fa7420060e32a760aeef15b8a96cf"),
        ("boot5", "fed6e9a2b210b07e7189a18574f6b8c4ec5bb49b"),
        ("6.bin", "20006f945c1b7b0e3c0415eecc0b148e5a6a1dfa"),
    )),
)


def _decrypt_boot2(data: bytes) -> bytes:
    """Address lines A0 and A1 are swapped where A3 is low: bytes 1 and 2 of
    every such group of 4 change places. Its own inverse."""
    out = bytearray(data)
    for i in range(0, len(out), 4):
        if not i & 8:
            out[i + 1], out[i + 2] = out[i + 2], out[i + 1]
    return bytes(out)


def _program(ctx: Context) -> bytearray:
    """The 24 KB program image from the first program zip that is there."""
    for zip_name, roms in _PROGRAM_SETS:
        if not ctx.zip_path(zip_name).is_file():
            continue

        image = bytearray()
        for name, sha1 in roms:
            rom = ctx.rom(name, sha1, zip=zip_name)
            image += _decrypt_boot2(rom) if name == _ENCRYPTED_ROM else rom
        return image

    names = ", ".join(zip_name for zip_name, _ in _PROGRAM_SETS)
    raise ConversionError(f"{names}: zip not found, one of them holds the program ROMs")


def _convert(ctx: Context) -> None:
    image = _program(ctx)

    charmap(ctx, "mspacman_tilemap", "5e", "mspacman_tilemap.h", compress=True)
    spritemap(ctx, "mspacman_sprites", "pacman", ["5f"], "mspacman_spritemap.h", compress=True)

    with ctx.header("mspacman_rom.h") as f:
        emit_compressed(f, "mspacman_rom", "unsigned char", "", len(image), list(image))


JOB = Job(name="mspacman", convert=_convert, machine="mspacman",
          zips=("mspacmab.zip", "mspacmbe.zip", "mspacman.zip"), deps=("pacman",))
