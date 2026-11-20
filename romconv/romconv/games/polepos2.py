# Pole Position II (Namco 1983), MAME namco/polepos.cpp ROM_START( polepos2 ) (Japan), files of
# romszip/polepos2.zip. Same board as Pole Position: conversion in games/polepos.py. Differences:
# sub2 has 0x6000 bytes of ROM, alpha and background 512 chars, two more big sprite ROMs, own
# colour PROMs, the engine ROM twice and four 52xx voice ROMs. The 54xx program comes from the
# namco54 job.
from romconv.core.context import Context
from romconv.core.job import Job
from romconv.games import polepos

_ENGINE = ("pp4_15.6a", "dad7c0aa24aef593c84e21f7f8858ca7ada86364")   # pp4_16.5a: same ROM

_ROMS = polepos.RomSet(
    z80=(("pp4_9.6h", "0c60cbb777fe72dfd11c6f3e9da806a515cd0f8a"),
         ("pp4_10.5h", "6048a8e858824936901e8e3e6b65d7505ccd82b4")),
    sub1=((("pp4_2.8l", "563ba42098d330801a992cd9c008c4cbbb993530"),
           ("pp4_1.8m", "414ea7e43e62a573ad8971a7045f61eb997cf94e")),),
    sub2=((("pp4_6.4l", "5527cb1864248208b10d219a50ad742f286a119f"),
           ("pp4_5.4m", "f42cf61fe696dd7e282b29e2234ea7f487ec2372")),
          (("pp4_8.3l", "45959355cad1a48f19ae14193374e03d4f9965c7"),
           ("pp4_7.3m", "2877de9641516767170c0109900955cc7d1ff402"))),
    alpha=("pp4_28.1f", "b7c7fb3a5076aa4d0e0cf3256ece9a6194315626"),
    background=("pp4_29.1e", "ae905d0ae802d1010b2c1f1a13e88a1f0dbe57da"),
    small=(("pp4_25.1n", "2c497f1d278ba6730752706a0d1b5a5a0fec3d5b"),
           ("pp4_26.1m", "21038a78eb73d520e3e1ae8e1c0047d06b94cdab")),
    big=(("pp1_17.5n", "0938f5f9f5cc6d7c1096c569449db78dbc42da01"),
         ("pp1_19.4n", "8f830549a629b019125e59801e5027e4e4b3c0f2"),
         ("pp1_21.3n", "b56d84e5e5e0ddeb0e71851ba66e5fa1b1409551"),
         ("pp4_23.2n", "8545e0a9b6ebf8c2903321ceb9c4d693db10d750"),
         ("pp1_18.5m", "b26d505266ccf23bfd867f881756c3251c80f57b"),
         ("pp1_20.4m", "af7be549c5fa47551a8dca4c0a531552147fa50f"),
         ("pp1_22.3m", "1d88a3069e9b15febd2835dd63e5511b3b2a6b45"),
         ("pp4_24.2m", "84136142ef4bdcd97ede2209ecb16745960ac393")),
    proms=((0x000, ("pp4-7.8l", "f24b345448e4f4ef4e2f3b057b81d399cf427f88")),
           (0x100, ("pp4-8.9l", "3820d1fa99013ed18de5d9400ad376cc446d1217")),
           (0x200, ("pp4-9.10l", "6946e1c209eec0a4b75778ae88111e6cb63c63fb")),
           (0x300, ("pp4-10.2h", "d5baa29930530a8930b44a374e285de849c2a6ce")),
           (0x400, ("pp4-11.4d", "e4388e354420be3f99594a10c091e3d2f745cc04")),
           *polepos.VPOS_PROMS,
           (0x800, ("pp4-12.3c", "27b3ebc92d3a2a5c0432bde018a0e43669041d50")),
           (0xc00, ("pp4-6.6m", "ad58dfebd0ce8226285c2671c3b7797852c26d07"))),
    engine=(_ENGINE, _ENGINE),
    voice=(("pp1_11.2e", "ff8c690471944d414931fb88666594ef608997f8"),
           ("pp1_13.1e", "88a397276038cc2fc05f2c18472e6b7cef167f2e"),
           ("pp1_12.2f", "38298093bb97ea8647fe187359cae05b65e1c616"),
           ("pp1_14.1f", "c76f529cae718674ce97a1a599a3c6eaf6bf561a")),
)


def _convert(ctx: Context) -> None:
    polepos.convert(ctx, "polepos2", _ROMS)


JOB = Job(name="polepos2", convert=_convert, machine="polepos2", zips=("polepos2.zip",), deps=("namco54",),
          plan=True)
