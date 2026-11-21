"""Convert MAME esb (The Empire Strikes Back, Atari 1985; romszip/esb.zip) into galagino headers.

Star Wars board (games/starwars.py) with banked main ROM, MAME atari/starwars.cpp ROM_START(esb),
init_esb. Every main ROM page is an 8 KiB planned asset, so the Arena solver can leave cold
pages in flash per layout:

  esb_bank1_<e>      0x6000-0x7fff, outlatch Q4 entry e (136031-101 low / high half)
  esb_slap_<n>       0x8000-0x9fff, slapstic bank n (136031-105, -106)
  esb_bank2_<e>_<p>  0xa000 + 0x2000 p, Q4 entry e (136031-102, -203, -104 low / high half)
  esb_srom_lo, _hi   sound 0x4000-0x7fff, 0xc000-0xffff
  esb_vrom           AVG vector ROM 0x3000-0x3fff
  esb_mproms         matrix processor microcode

The zip names the files 136031.1xx; the SHA1s are MAME's.
"""
from romconv.core.context import Context
from romconv.core.job import Job
from romconv.emit.asset import emit_compressed
from romconv.emit.write import banner
from romconv.games.starwars import microcode

_PAGE = 0x2000
_BANK1 = ("136031.101", "d228ff076faa7f9605badeee3b827adb62593e0a")
_BANK2 = (("136031.102", "976256acf4499dc396542a117910009a8808f448"),   # 0xa000
          ("136031.203", "a13074e83f0f57d65096d7f49ae78f33ab00c479"),   # 0xc000
          ("136031.104", "541cfd004b1736b6cec13836dfa813f00eedeed0"))   # 0xe000
_SLAPSTIC = (("136031.105", "9363fd5b1fce62c2306b448a7766eaf7ec97cdf5"),  # banks 0, 1
             ("136031.106", "44dd018b406f95e1512ce92923c2c87f1458844f"))  # banks 2, 3
_VECTOR = ("136031.111", "76f15395c9fdcd80dd241307a377031a1f44e150")
# 0x4000 / 0xc000 and 0x6000 / 0xe000 (ROM_CONTINUE)
_SOUND = (("136031.113", "b1a93af76de79b902317eebbc50b400b1f8c1e3c"),
          ("136031.112", "52de5b82bb85d7c9caad2047e540d0748aa93ba5"))
_MATH_PROMS = (("136031.110", "c196f1a592bd1ac482a81e23efa224d9dfaefc0a"),  # PROM 0 (7h)
               ("136031.109", "cefca71f025f92a193c5a7d8b5ab8be10db2fd44"),  # PROM 1 (7j)
               ("136031.108", "9ef7af898a3e29d03f35045901023615a6a55205"),  # PROM 2 (7k)
               ("136031.107", "0a6438e6c106d98e5d67a019751e1584324f5e5c"))  # PROM 3 (7l)


def _halves(data: bytes) -> tuple[bytes, bytes]:
    return data[:_PAGE], data[_PAGE:]


def _main_pages(roms: dict[str, bytes]) -> dict[str, bytes]:
    """Asset name -> 8 KiB main ROM page, from file name -> contents."""
    pages = {}
    for e, half in enumerate(_halves(roms[_BANK1[0]])):
        pages[f"esb_bank1_{e}"] = half
    for i, (name, _) in enumerate(_SLAPSTIC):
        for j, half in enumerate(_halves(roms[name])):
            pages[f"esb_slap_{2 * i + j}"] = half
    for p, (name, _) in enumerate(_BANK2):
        for e, half in enumerate(_halves(roms[name])):
            pages[f"esb_bank2_{e}_{p}"] = half
    return pages


def _bytes(f, name: str, data: bytes) -> None:
    emit_compressed(f, name, "unsigned char", "", len(data), data)


def _convert(ctx: Context) -> None:
    roms = {name: bytes(ctx.rom(name, sha1)) for name, sha1 in (_BANK1, *_BANK2, *_SLAPSTIC)}
    with ctx.header("esb_rom.h") as f:
        f.write(banner(__file__))
        for name, page in _main_pages(roms).items():
            _bytes(f, name, page)

    lo, hi = (_halves(bytes(ctx.rom(name, sha1))) for name, sha1 in _SOUND)
    with ctx.header("esb_srom.h") as f:
        f.write(banner(__file__))
        _bytes(f, "esb_srom_lo", lo[0] + hi[0])
        _bytes(f, "esb_srom_hi", lo[1] + hi[1])

    with ctx.header("esb_vrom.h") as f:
        f.write(banner(__file__))
        _bytes(f, "esb_vrom", bytes(ctx.rom(*_VECTOR)))
        micro = microcode([bytes(ctx.rom(name, sha1)) for name, sha1 in _MATH_PROMS])
        emit_compressed(f, "esb_mproms", "unsigned short", "", len(micro), micro)


JOB = Job(name="esb", convert=_convert, machine="esb", zips=("esb.zip",), plan=True)
