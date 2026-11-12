#!/usr/bin/env python3
"""PC profile: where both cores of a DEBUG_PROFILE firmware spend their time.

Drives the debug link's "@prof" (src/debug/pc_profile.h): starts a game,
samples both cores' program counters for a while, maps the 64 byte code
buckets to the ELF's symbols. Per game and core it prints

- the share of samples in IRAM, flash and ROM code,
- how many bytes of flash code hold 90 / 95 / 99 % of the flash samples
  (the code that competes for the flash cache),
- the hottest functions.

    DEFINES=DEBUG_PROFILE tools/pio run -e azdelivery-local -t upload
    uv run --with pyserial python tools/prof.py /dev/ttyUSB0 --env azdelivery-local \\
        --elf .pio/build/azdelivery-local/GALAGINOMAX_v1.0.0_release.elf --games gorf,swat

The profile build has its own link layout: what runs is the same as in the
shipped image, what a flash cache miss costs there is not measured here.
"""
import argparse
import glob
import json
import os
import re
import subprocess
import sys
import time

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import fps_gate  # noqa: E402

BUCKET_BYTES = 64        # PcProfile::BUCKET_BYTES
UNKNOWN = "(no symbol)"
SHARES = (0.90, 0.95, 0.99)
TOP = 12

HEADER = re.compile(r"^@prof (\w+) samples=(\d+) idle=(\d+) outside=(\d+) dropped=(\d+)$")
BUCKETS = re.compile(r"^@prof (\w+)((?: [0-9a-f]+:\d+)+)$")
NM_LINE = re.compile(r"^([0-9a-f]+) ([0-9a-f]+) [tTwW] (.+)$")


class Core:
    def __init__(self, samples, idle, outside, dropped):
        self.samples, self.idle, self.outside, self.dropped = samples, idle, outside, dropped
        self.buckets = {}  # first address -> hits


def parse(lines):
    """Reply lines of "@prof 0" -> {core name: Core}."""
    cores = {}
    for line in lines:
        m = HEADER.match(line)
        if m:
            cores[m.group(1)] = Core(*map(int, m.groups()[1:]))
            continue
        m = BUCKETS.match(line)
        if m:
            for item in m.group(2).split():
                address, hits = item.split(":")
                cores[m.group(1)].buckets[int(address, 16)] = int(hits)
    return cores


def text_symbols(nm_output):
    """(address, size, name) of the code symbols of `nm -S -C`, by address."""
    symbols = []
    for line in nm_output.splitlines():
        m = NM_LINE.match(line)
        if m and int(m.group(2), 16):
            symbols.append((int(m.group(1), 16), int(m.group(2), 16), m.group(3)))
    return sorted(symbols)


def by_symbol(buckets, symbols):
    """Hits per symbol name: a bucket's hits split by the bytes each symbol has in it."""
    out = {}
    for address, hits in buckets.items():
        end = address + BUCKET_BYTES
        covered = 0
        for start, size, name in symbols:
            overlap = min(end, start + size) - max(address, start)
            if overlap > 0:
                out[name] = out.get(name, 0) + hits * overlap / BUCKET_BYTES
                covered += overlap
        if covered < BUCKET_BYTES:
            out[UNKNOWN] = out.get(UNKNOWN, 0) + hits * (BUCKET_BYTES - covered) / BUCKET_BYTES
    return out


def hot_bytes(buckets, share):
    """Bytes of the fewest buckets that hold `share` of the hits."""
    need = sum(buckets.values()) * share
    seen = count = 0
    for hits in sorted(buckets.values(), reverse=True):
        if seen >= need:
            break
        seen += hits
        count += 1
    return count * BUCKET_BYTES


def region(address, regions):
    for name, start, end in regions:
        if start <= address < end:
            return name
    return "rom"


def elf_regions(elf, tool_prefix):
    """IRAM and flash code ranges from the ELF's section headers."""
    out = subprocess.run([tool_prefix + "objdump", "-h", elf], capture_output=True, text=True,
                         check=True).stdout
    regions = []
    for name, section in (("iram", ".iram0.text"), ("flash", ".flash.text")):
        m = re.search(rf"\s{re.escape(section)}\s+([0-9a-f]+)\s+([0-9a-f]+)", out)
        if m:
            start = int(m.group(2), 16)
            regions.append((name, start, start + int(m.group(1), 16)))
    return regions


def find_tools():
    hits = glob.glob(os.path.expanduser("~/.platformio/packages/*/bin/xtensa-esp32-elf-nm"))
    if not hits:
        sys.exit("xtensa-esp32-elf-nm not found: pass --tools PREFIX")
    return hits[0][:-len("nm")]


def measure(link, game, args):
    link.command(f"@game {game}", lambda l: l == "@game ok", fps_gate.START_TIMEOUT_S)
    time.sleep(args.warmup)
    link.command("@prof 1", lambda l: l == "@prof ok")
    time.sleep(args.seconds)
    return parse(link.command("@prof 0", lambda l: l == "@prof end", 30))


def report(name, cores, symbols, regions):
    """Prints one game; returns {core: flash buckets holding SHARES[1] of its flash samples}."""
    hot = {}
    for core_name, core in cores.items():
        busy = core.samples - core.idle
        by_region = {}
        for address, hits in core.buckets.items():
            r = region(address, regions)
            by_region[r] = by_region.get(r, 0) + hits
        counted = sum(by_region.values()) or 1
        flash = {a: h for a, h in core.buckets.items() if region(a, regions) == "flash"}

        shares = " ".join(f"{r} {100 * by_region.get(r, 0) / counted:.0f}%" for r in ("iram", "flash", "rom"))
        sizes = " ".join(f"{int(s * 100)}%: {hot_bytes(flash, s) / 1024:.1f} KB" for s in SHARES)
        print(f"{name} {core_name}: {core.samples} samples, busy {100 * busy / (core.samples or 1):.0f}%, "
              f"{shares}, dropped {core.dropped}, outside {core.outside}")
        print(f"  flash code holding its samples: {sizes} (all: {len(flash) * BUCKET_BYTES / 1024:.1f} KB)")

        names = by_symbol(core.buckets, symbols)
        for symbol, hits in sorted(names.items(), key=lambda kv: -kv[1])[:TOP]:
            where = next((region(a, regions) for a, _, n in symbols if n == symbol), "rom")
            print(f"  {100 * hits / counted:5.1f}%  {where:5}  {symbol[:90]}")

        need = sum(flash.values()) * SHARES[1]
        seen = 0
        hot[core_name] = set()
        for address, hits in sorted(flash.items(), key=lambda kv: -kv[1]):
            if seen >= need:
                break
            seen += hits
            hot[core_name].add(address)
    return hot


def main():
    ap = argparse.ArgumentParser(description=__doc__.split("\n")[0])
    ap.add_argument("port")
    ap.add_argument("--elf", required=True, help="ELF of the flashed DEBUG_PROFILE image")
    ap.add_argument("--env", help="firmware.toml env of the image: --games takes names")
    ap.add_argument("--games", help="comma separated game indices or names (default: all)")
    ap.add_argument("--seconds", type=float, default=60, help="sampled time per game")
    ap.add_argument("--warmup", type=float, default=12, help="seconds after a game start (boot)")
    ap.add_argument("--tools", help="toolchain prefix, e.g. .../bin/xtensa-esp32-elf-")
    ap.add_argument("--raw", metavar="FILE", help="save every game's buckets as JSON")
    args = ap.parse_args()

    tools = args.tools or find_tools()
    nm = subprocess.run([tools + "nm", "-S", "-C", args.elf], capture_output=True, text=True, check=True)
    symbols = text_symbols(nm.stdout)
    regions = elf_regions(args.elf, tools)

    link = fps_gate.Link(args.port)
    link.wait_ready()
    count, _ = link.info()
    names = [str(i) for i in range(count)]
    if args.env:
        src = os.path.join(os.path.dirname(os.path.abspath(__file__)), "..", "src", "machines.h")
        with open(src) as f:
            names = fps_gate.env_games(args.env, f.read())
    games = range(count)
    if args.games:
        games = [names.index(g) if g in names else int(g) for g in args.games.split(",")]
    link.command("@sound 0", lambda l: l == "@sound ok")

    union = {}
    raw = {}
    for game in games:
        cores = measure(link, game, args)
        raw[names[game]] = {c: {"samples": v.samples, "idle": v.idle, "outside": v.outside,
                                "dropped": v.dropped, "buckets": {f"{a:x}": h for a, h in v.buckets.items()}}
                            for c, v in cores.items()}
        for core, buckets in report(names[game], cores, symbols, regions).items():
            union.setdefault(core, set()).update(buckets)
        print(flush=True)

        # after every game: a long run keeps what it has
        if args.raw:
            with open(args.raw, "w") as f:
                json.dump(raw, f)

    if count > 1:
        link.command("@game menu", lambda l: l == "@game ok")
    for core, buckets in union.items():
        print(f"all {len(games)} games, {core} core: {len(buckets) * BUCKET_BYTES / 1024:.1f} KB of flash code "
              f"hold {int(SHARES[1] * 100)}% of each game's flash samples")


if __name__ == "__main__":
    main()
