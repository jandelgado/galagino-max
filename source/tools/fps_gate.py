#!/usr/bin/env python3
"""Frame time gate: measures every game of a flashed firmware on the device.

Drives the firmware's debug link (src/debug/debug_link.h) over the serial
console: starts each game, lets it run, reads the frame time histograms of
both cores. The image is not rebuilt for it, so the numbers are those of
the image that ships.

    uv run --with pyserial python tools/fps_gate.py /dev/ttyUSB0
    ... --games 3,17 --seconds 60 --budget-ms 16.0 --threshold-ms 14.5

Pass, per game and core: p99 <= threshold and no frame over the budget
after the warmup. Exit status 1 if a game fails.
"""
import argparse
import os
import re
import sys
import time

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import firmware_config  # noqa: E402

BUCKET_MS = 0.25          # FrameStats::BUCKET_US
BAUD = 115200
REPLY_TIMEOUT_S = 5.0
BOOT_TIMEOUT_S = 20.0
START_TIMEOUT_S = 60.0    # remote builds download the game
CORES = ("video", "emulation")
# a late unpack stalls a frame: reported with its size, the game still fails
UNPACK_LOG = re.compile(r"^Asset: unpacked (\d+) bytes")

PERF = re.compile(r"^@perf (\w+) frames=(\d+) max=(\d+) hist=(\S*)$")
INFO = re.compile(r"^@info games=(\d+) game=(-?\d+)$")


class Stats:
    """Frame times of one core: histogram in BUCKET_MS steps and the maximum."""

    def __init__(self, frames, max_us, hist):
        self.frames = frames
        self.max_ms = max_us / 1000
        self.hist = hist  # bucket -> frames

    @classmethod
    def parse(cls, line):
        m = PERF.match(line.strip())
        if not m:
            return None, None
        hist = {}
        for item in filter(None, m.group(4).split(",")):
            bucket, frames = item.split(":")
            hist[int(bucket)] = int(frames)
        return m.group(1), cls(int(m.group(2)), int(m.group(3)), hist)

    def percentile(self, p):
        """Upper edge in ms of the bucket holding the p-th percentile frame."""
        total = sum(self.hist.values())
        if not total:
            return 0.0
        need = total * p / 100
        seen = 0
        for bucket in sorted(self.hist):
            seen += self.hist[bucket]
            if seen >= need:
                return (bucket + 1) * BUCKET_MS
        return (max(self.hist) + 1) * BUCKET_MS

    def over(self, budget_ms):
        """Frames in buckets that lie entirely above the budget."""
        return sum(n for bucket, n in self.hist.items() if bucket * BUCKET_MS >= budget_ms)

    def passes(self, budget_ms, threshold_ms):
        return self.frames > 0 and self.percentile(99) <= threshold_ms and not self.over(budget_ms)


def menu_order(machines_h):
    """Game names in the order of machines[] (the menu's and @game's index)."""
    table = machines_h[machines_h.index("constexpr machineInfo machines[]"):]
    return [g.lower() for g in re.findall(r"^#ifdef GAME_(\w+)$", table, re.M)]


def env_games(env, machines_h):
    """Names of an env's games by @game index; a remote env holds every game."""
    cfg = firmware_config.load()
    defines = firmware_config.env_defines(cfg, env)
    order = menu_order(machines_h)
    if "ASSETS_REMOTE" in defines:
        return order
    enabled = {d[len("ENABLE_"):].lower() for d in defines if d.startswith("ENABLE_")}
    return [g for g in order if g in enabled]


class Link:
    def __init__(self, port, dtr=False):
        import serial  # pyserial, only needed with a device
        # DTR and RTS low; the open still pulses them and resets an ESP32
        # dev board: wait_ready() covers the boot. The Pico's USB CDC only
        # answers with DTR high (--dtr).
        self.port = serial.Serial(baudrate=BAUD, timeout=0.2)
        self.port.port = port
        self.port.dtr = dtr
        self.port.rts = False
        self.port.open()

    def command(self, text, done, timeout=REPLY_TIMEOUT_S):
        """Sends a command, returns the '@' lines up to the one `done` accepts."""
        self.port.reset_input_buffer()
        self.port.write((text + "\n").encode())
        lines = []
        end = time.time() + timeout
        while time.time() < end:
            line = self.port.readline().decode("utf-8", "replace").strip()
            if not line.startswith("@"):
                continue
            lines.append(line)
            if line.startswith("@error"):
                raise RuntimeError(f"{text}: {line}")
            if done(line):
                return lines
        raise TimeoutError(f"{text}: no reply")

    def wait_ready(self, timeout=BOOT_TIMEOUT_S):
        """Returns once the device answers (it may be booting)."""
        end = time.time() + timeout
        while True:
            try:
                self.command("@info", INFO.match, 1.0)
                return
            except TimeoutError:
                if time.time() > end:
                    raise

    def listen(self, seconds):
        """Console lines of the next `seconds` that are no replies (firmware log)."""
        lines = []
        end = time.time() + seconds
        while time.time() < end:
            line = self.port.readline().decode("utf-8", "replace").strip()
            if line and not line.startswith("@"):
                lines.append(line)
        return lines

    def info(self):
        line = self.command("@info", INFO.match)[-1]
        m = INFO.match(line)
        return int(m.group(1)), int(m.group(2))

    def perf(self):
        """Histograms since the last perf(); the device restarts them."""
        lines = self.command("@perf", lambda l: l.startswith("@perf " + CORES[-1]))
        return dict(Stats.parse(l) for l in lines if l.startswith("@perf"))


def measure(link, game, args):
    link.command(f"@game {game}", lambda l: l == "@game ok", START_TIMEOUT_S)
    # read through the warmup: a host that stops reading lets the device's
    # USB buffer fill, it cuts a line and the next reply glues to it
    link.listen(args.warmup)
    link.perf()  # drop start and warmup frames
    log = link.listen(args.seconds)
    stats = link.perf()

    # MASTER_ATTRACT_GAME_TIMEOUT returns to the menu: the numbers would be the menu's
    running = link.info()[1]
    if running != game:
        raise RuntimeError(f"game {game} was left during the measurement (now {running}): "
                           "shorten --seconds")
    return stats, [int(m.group(1)) for m in map(UNPACK_LOG.match, log) if m]


def row(game, name, result, args):
    stats, unpacks = result
    cells = [f"{game:>4} {name:<14}"]
    ok = True
    for core, budget_ms in zip(CORES, (args.budget_ms, args.emulation_budget_ms)):
        s = stats.get(core)
        if s is None:
            cells.append(f"{'-':>31}")
            ok = False
            continue
        cells.append(f"{s.frames:6d} {s.percentile(50):6.2f} {s.percentile(99):6.2f} {s.max_ms:6.2f} "
                     f"{s.over(budget_ms):4d}")
        ok = ok and s.passes(budget_ms, args.threshold_ms)
    cells.append(("ok" if ok else "FAIL") + (f" (late unpack: {', '.join(map(str, unpacks))} B)" if unpacks else ""))
    return "  ".join(cells), ok


def markdown_row(name, result, args):
    """One game as a row of the result table (source/fps/<env>.md)."""
    stats, unpacks = result
    cells = [name]
    ok = True
    for core, budget_ms in zip(CORES, (args.budget_ms, args.emulation_budget_ms)):
        s = stats.get(core)
        if s is None:
            cells += ["-"] * 4
            ok = False
            continue
        cells += [f"{s.percentile(50):.2f}", f"{s.percentile(99):.2f}", f"{s.max_ms:.2f}",
                  str(s.over(budget_ms))]
        ok = ok and s.passes(budget_ms, args.threshold_ms)
    cells.append(("ok" if ok else "FAIL") + (", late unpack" if unpacks else ""))
    return "| " + " | ".join(cells) + " |"


def markdown(env, args, rows, date):
    """The result page: how the run was made, one row per game."""
    columns = ["game"]
    for core in CORES:
        columns += [f"{core} median", "p99", "max", "over"]
    columns.append("result")
    return "\n".join([
        f"# Frame times: {env}",
        "",
        f"`tools/fps_gate.py --env {env}`, {date}, {'demo sounds' if args.sound else 'silent attract'}, "
        f"{args.seconds:g} s per game after a {args.warmup:g} s warmup.",
        f"Times in ms per frame of work; over = frames above {args.budget_ms:g} ms (video core) or",
        f"{args.emulation_budget_ms:g} ms (emulation core). Pass: p99 <= {args.threshold_ms:g} and no frame over.",
        "",
        "| " + " | ".join(columns) + " |",
        "|" + "------|" * len(columns),
    ] + rows) + "\n"


def main():
    ap = argparse.ArgumentParser(description=__doc__.split("\n")[0])
    ap.add_argument("port")
    ap.add_argument("--env", help="firmware.toml env of the flashed image: prints game names, "
                    "--games takes names")
    ap.add_argument("--games", help="comma separated game indices (default: all)")
    ap.add_argument("--seconds", type=float, default=90,
                    help="measured time per game; long enough for the attract demo to play")
    ap.add_argument("--warmup", type=float, default=4, help="seconds dropped after a game start")
    ap.add_argument("--budget-ms", type=float, default=16.0,
                    help="video core frame budget (half rate pad: 16)")
    ap.add_argument("--emulation-budget-ms", type=float, default=16.67,
                    help="emulation core frame budget (one 60 Hz frame)")
    ap.add_argument("--threshold-ms", type=float, default=14.5, help="p99 limit")
    ap.add_argument("--sound", action="store_true", help="attract mode with demo sounds")
    ap.add_argument("--markdown", metavar="FILE", help="write the result table, e.g. fps/<env>.md")
    ap.add_argument("--dtr", action="store_true", help="open with DTR high (RP2350 USB CDC)")
    args = ap.parse_args()

    link = Link(args.port, args.dtr)
    link.wait_ready()
    count, _ = link.info()
    names = [""] * count
    if args.env:
        src = os.path.join(os.path.dirname(os.path.abspath(__file__)), "..", "src", "machines.h")
        with open(src) as f:
            names = env_games(args.env, f.read())
        if len(names) != count:
            sys.exit(f"env {args.env} has {len(names)} games, the device {count}: wrong image?")
    games = range(count)
    if args.games:
        games = [names.index(g) if g in names else int(g) for g in args.games.split(",")]
    link.command(f"@sound {int(args.sound)}", lambda l: l == "@sound ok")

    head = "frames median    p99    max over"
    print(f"{'game':<19}  {'video ' + head:<31}  {'emulation ' + head:<31}")
    failed = []
    table = []
    for game in games:
        result = measure(link, game, args)
        line, ok = row(game, names[game], result, args)
        print(line, flush=True)
        table.append(markdown_row(names[game] or str(game), result, args))
        if not ok:
            failed.append(game)

    if args.markdown:
        with open(args.markdown, "w") as f:
            f.write(markdown(args.env or "device", args, table, time.strftime("%Y-%m-%d")))

    if count > 1:
        link.command("@game menu", lambda l: l == "@game ok")
    print(f"\n{len(failed)} of {len(games)} games fail" + (f": {failed}" if failed else ""))
    sys.exit(1 if failed else 0)


if __name__ == "__main__":
    main()
