"""Pick the game list of an env that packs the most games into its flash.

    uv run python -m dev.games_max ENV OBJDIR --built BYTES [--margin N]
                                   [--built-dram BYTES --dram N] [--must X,Y] [--write]

ENV: an env of _TARGETS, its list in [games] of source/firmware.toml is the
output. The pick is flashpick.fit(), a function of three inputs:

OBJDIR: objects of a firmware for this board and layout with every game of
core, 4mb and 16mb (GAMES), and without LTO, so each function keeps its own
section. The link fails on purpose (the image is too big); the objects stay.
    ESP32: DEFINES=GAME_NO_IRAM and an extra ini (pio -c) that includes
    source/platformio.ini, sets its own build_dir and
    board_build.cmake_extra_args = -DGALAGINO_NO_LTO=1;
    <build_dir>/azdelivery-local/src
    RP2350: BUILD_DIR=<dir> ports/rp2350/build.sh ENV;
    <dir>/CMakeFiles/galagino.dir
--built: the image size of ENV with the list that is in firmware.toml now. It
calibrates the model (SDK libraries, linker relaxation) as one offset.
flash budget: _TARGETS, minus --margin.

--built-dram / --dram: static DRAM (ESP32: dram0 data + bss,
xtensa-esp32-elf-size -A) of that build calibrates the DRAM model the same way;
--dram caps it. Static DRAM comes out of the heap Arena block A needs: a
HEAP_PROBE sweep gives the headroom, so --dram = built DRAM + (min_free - bar).
The RP2350 link checks its RAM itself (ports/rp2350/ram_check.ld).
"""
import argparse
import collections
import re
import sys
from dataclasses import dataclass
from pathlib import Path

from romconv.plan import flashpick, layout, objgraph

_REPO = Path(__file__).resolve().parents[2]
_CONFIG = _REPO / "source" / "firmware.toml"
_MACHINES_H = _REPO / "source" / "src" / "machines.h"
_CANDIDATES = ("core", "4mb", "16mb")   # together every game


@dataclass(frozen=True)
class _Target:
    games: str     # list of [games] the env builds
    budget: int    # most bytes of its image


# a wrong budget shows in the build: the link or the partition check fails
_TARGETS = {
    "azdelivery-max": _Target("max", 0x3f0000),                        # app0 of partitions.csv
    "pico2w_dvi-max_bt": _Target("max_bt", 4 * 1024 * 1024 - 12288),   # minus BT_BANK_BYTES (CMakeLists.txt)
}
_ENTRY = ("app_main", "main")   # ESP-IDF, pico-sdk
_CREATE = re.compile(r"_Z13createMachineI(\d+)([A-Za-z0-9_]+?)EP11machineBasev")
_LOGO = re.compile(r"_ZN(\d+)([A-Za-z0-9_]+?)(4logoEv|8menuLeds)")
_GUARD = re.compile(r"\s*#\s*if(?:def)?\s+(?:defined\()?GAME_([A-Z0-9_]+)")


def _length_prefixed(m):
    n = int(m.group(1))
    return m.group(2)[:n] if len(m.group(2)) >= n else None


def _classes_by_game():
    out = collections.defaultdict(set)
    game = None
    for line in _MACHINES_H.read_text().splitlines():
        m = _GUARD.match(line)
        if m:
            game = m.group(1)
        elif re.match(r"\s*#\s*endif", line):
            game = None
        for cls in re.findall(r"createMachine<([A-Za-z0-9_]+)>", line):
            if game:
                out[game].add(cls)
    return out


def _roots(graph, classes):
    """(base roots, {game: roots}): the entry point and the static constructors,
    createMachine<X> / X::logo / X::menuLeds per game."""
    entry = next((graph.symbols[name] for name in _ENTRY if name in graph.symbols), None)
    if entry is None:
        sys.exit("no entry point in the objects: " + " or ".join(_ENTRY))

    game_of = {cls: game for game, cl in classes.items() for cls in cl}
    per_game = collections.defaultdict(list)
    for name, key in graph.symbols.items():
        m = _CREATE.match(name) or _LOGO.match(name)
        cls = _length_prefixed(m) if m else None
        if cls in game_of:
            per_game[game_of[cls]].append(key)
    return [entry, *graph.constructors], per_game


# upper case, as the GAME_ guards of machines.h
def _read_games(name):
    return [g.upper() for g in layout.read_list(_CONFIG, name)]


def _write_games(name, games, own):
    layout.write_list(_CONFIG, name, [g.lower() for g in sorted(games, key=lambda g: own.get(g, 0))])


def _parse_args(argv):
    ap = argparse.ArgumentParser(prog="dev.games_max", description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("env", choices=_TARGETS)
    ap.add_argument("objdir", type=Path)
    ap.add_argument("--built", type=int, required=True, help="image bytes of the env with its current list")
    ap.add_argument("--margin", type=int, default=8192, help="bytes kept free (default 8192)")
    ap.add_argument("--built-dram", type=int, help="static DRAM bytes of the env with its current list")
    ap.add_argument("--dram", type=int, help="static DRAM budget (with --built-dram)")
    ap.add_argument("--must", default="", help="comma separated games that stay in")
    ap.add_argument("--write", action="store_true", help="write the pick into firmware.toml")
    a = ap.parse_args(argv)
    if (a.dram is None) != (a.built_dram is None):
        ap.error("--dram and --built-dram go together")
    return a


def _read_groups(objdir):
    graph = objgraph.read(objdir)
    base_roots, game_roots = _roots(graph, _classes_by_game())
    missing = sorted({g for name in _CANDIDATES for g in _read_games(name)} - set(game_roots))
    if missing:
        raise ValueError("not in the objects, convert (romconv) and compile first: " + " ".join(missing))
    return flashpick.groups(graph.sections, base_roots, game_roots)


def _report(groups, current, chosen, flash, dram, margin):
    model_flash, model_dram = flashpick.cost(groups, current)
    print(f"model: base {groups.base[0]} B + {len(groups.shared)} groups; current list {len(current)} games "
          f"-> model {model_flash} B, built {flash.built} B, offset {flash.built - model_flash:+d} B")
    if dram:
        print(f"DRAM: model {model_dram} B, built {dram.built} B, offset {dram.built - model_dram:+d} B")
    print("\nshared groups over 8 KB (paid once per set):")
    for m, size in sorted(groups.shared.items(), key=lambda kv: -kv[1][0]):
        if len(m) > 1 and size[0] >= 8192:
            print(f"  {size[0]:8d}  {' '.join(sorted(m)) if len(m) <= 6 else f'{len(m)} games'}")

    print(f"\npick: {len(chosen.games)} games, predicted image {chosen.flash} B of {flash.cap + margin} (margin {margin})")
    if dram:
        print(f"  static DRAM {chosen.dram} B of {dram.cap}")
    print("  in :", " ".join(sorted(set(chosen.games) - set(current))) or "-")
    print("  out:", " ".join(sorted(set(current) - set(chosen.games))) or "-")


def main(argv):
    a = _parse_args(argv)
    target = _TARGETS[a.env]
    try:
        groups = _read_groups(a.objdir)
        current = _read_games(target.games)
        flash = flashpick.Limit(built=a.built, cap=target.budget - a.margin)
        dram = flashpick.Limit(built=a.built_dram, cap=a.dram) if a.dram is not None else None
        chosen = flashpick.fit(groups, current, flash, dram, must={g for g in a.must.split(",") if g})
    except ValueError as e:
        sys.exit(f"games_max: {e}")

    _report(groups, current, chosen, flash, dram, a.margin)
    own = {g: size[0] for m, size in groups.shared.items() for g in m if len(m) == 1}
    print("\nbytes per game alone (own sections; shared groups above come on top):")
    for g in sorted(own, key=own.get):
        print(f"  {g:14s} {own[g]:8d} {'in' if g in chosen.games else ''}")
    if a.write:
        _write_games(target.games, chosen.games, own)
        print(f"\nwrote {len(chosen.games)} games to [games] {target.games} of {_CONFIG}: build {a.env} to confirm the size")


if __name__ == "__main__":
    main(sys.argv[1:])
