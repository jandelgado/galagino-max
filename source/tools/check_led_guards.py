#!/usr/bin/env python3
"""Fail if an ELF has a guard variable in a machine's LED code.

A guard means a function static is initialized at run time: a `menu_leds`
table built from colors that are not `constexpr` costs DRAM, a guard and
init code. Fix by making the named colors `static constexpr CRGB`.

Usage: check_led_guards.py ELF [--nm NM] | --selftest
Prints each guarded name, exits 1 if there is any.
"""
import argparse
import glob
import os
import subprocess
import sys

_GUARD = "guard variable for "


def find_guards(nm_output):
    """Names guarded inside a function whose name contains `Leds(`."""
    hits = []
    for line in nm_output.splitlines():
        idx = line.find(_GUARD)
        if idx < 0:
            continue
        name = line[idx + len(_GUARD):]
        if "Leds(" in name:
            hits.append(name)
    return hits


def _find_nm():
    hits = glob.glob(os.path.expanduser("~/.platformio/packages/*/bin/xtensa-esp32-elf-nm"))
    if not hits:
        sys.exit("xtensa-esp32-elf-nm not found: pass --nm")
    return hits[0]


def _selftest():
    sample = (
        "3ffb5048 b guard variable for zaxxon::gameLeds(hal::CRGB*)::idle_leds\n"
        "3ffb5050 b guard variable for PhoenixSound::render(short*)::table\n"
        "3ffb5058 b zaxxon::gameLeds(hal::CRGB*)::led\n"
    )
    assert find_guards(sample) == ["zaxxon::gameLeds(hal::CRGB*)::idle_leds"]
    assert find_guards("") == []
    print("selftest ok")


def main():
    parser = argparse.ArgumentParser(description=__doc__.splitlines()[0])
    parser.add_argument("elf", nargs="?")
    parser.add_argument("--nm")
    parser.add_argument("--selftest", action="store_true")
    args = parser.parse_args()
    if args.selftest:
        _selftest()
        return 0
    if not args.elf:
        parser.error("ELF required")

    out = subprocess.run([args.nm or _find_nm(), "-C", args.elf], capture_output=True,
                         text=True, check=True).stdout
    hits = find_guards(out)
    for name in hits:
        print(f"LED guard: {name}")
    return 1 if hits else 0


if __name__ == "__main__":
    sys.exit(main())
