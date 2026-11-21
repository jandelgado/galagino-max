"""Turn a video_fixture.lua capture into source/test/test_bosconian_video/mame_frames.h.

Per frame: MAME's render input (video RAM 8000-8fff, video registers 9800-9877 as last
written, the 05xx sets and the star phase the snapshot shows) and the panel as MAME's snapshot
gives it, in RGB565 (byte swapped, as the panel takes it). Snapshots are 288 x 224 (ROT0): the
playfield, the radar shifted to x 221-284. The panel (224 wide) shows the playfield on lines
0-223 and the radar rearranged in the band below (bosconian.h):
- line_crc: CRC32 of each playfield line, columns 0-220 (MAME's radar covers 221-223),
- band_crc: CRC32 of each band line left of the map: the radar text blocks, 1:1,
- map: the radar map at half size (every second pixel and line); map_mask marks the samples a
  radar dot's 4 x 4 box covers (the machine draws those dots at full size).

usage: python3 -m dev.bosconian.video_fixture <capture dir> <out.h>
"""
import sys
import zlib
from pathlib import Path

from PIL import Image

import zipfile

from romconv.games.bosconian import lfsr_next, palette, star_colors, stars
from romconv.gfx.color import rgb565_swapped

_WIDTH, _HEIGHT = 288, 224
_PF_W = 224               # panel width, the playfield whole
_RADAR_X = 221            # snapshot x of the radar (native 224) after MAME's 3 pixel shift
_NATIVE_TOP = 16          # native line of snapshot line 0
_BAND_LINES = 64
# radar tile rows (src, rows) to band tile row, panel x (bosconian.cpp HUD_BLOCKS)
_HUD_BLOCKS = ((2, 6, 0, 16), (8, 4, 0, 96), (26, 4, 4, 96))
_MAP_TOP, _MAP_LINES, _MAP_COLS, _MAP_X = 96, 112, 64, 176   # native lines, panel x
_VRAM_DOTS, _VRAM_ATTR, _FIRST_DOT, _DOTS = 0x3F0, 0x800, 4, 16
_STAR_ITEMS = ("m_enable", "m_set_a", "m_set_b")
_LFSR_SEED, _LFSR_PERIOD = 0x7FFF, 65535
_STAR_LINE, _STAR_LINES, _STAR_X_LIMIT = 256, 224, 224
# pre-visible LFSR steps of the 8 Y speeds (lines) and X speeds (starfield_05xx.cpp)
_PRE_LINES = (22, 23, 22, 23, 19, 20, 20, 22)
_PRE_X = (0, 1, 2, 3, -4, -3, -2, -1)
_MIN_STAR_HITS = 0.8
_ROMS = Path(__file__).resolve().parents[3] / "romszip" / "bosco.zip"
_PROM = "bos1-6.6b"
_BULLET_PENS = 4   # MAME's bullet pens sit between the sprites' and the stars'


def _mame_star_fix(png: Path, phase: int, set_a: int, set_b: int) -> Image.Image:
    """The snapshot with MAME's star pen offset undone.

    starfield_05xx draws star color c with pen STARS_COLOR_BASE + c, but bosco's palette puts
    4 bullet pens before the star pens: MAME shows star c in star color c - 4 (bullet color
    31 - c for c < 4). The board drives the 05xx color outputs straight: star c, star color c.
    A visible star pixel still in MAME's color gets the board's."""
    im = Image.open(png).convert("RGB")
    px = im.load()
    pal = palette(zipfile.ZipFile(_ROMS).read(_PROM))
    star = star_colors()
    for k, s, c in stars():
        d = (k - phase) % _LFSR_PERIOD
        if s not in (set_a, set_b) or not c or d >= _STAR_LINES * _STAR_LINE or d % _STAR_LINE >= _STAR_X_LIMIT:
            continue
        x, y = d % _STAR_LINE, d // _STAR_LINE
        mame = star[c - _BULLET_PENS] if c >= _BULLET_PENS else pal[31 - c]
        if rgb565_swapped(*px[x, y]) == mame:
            px[x, y] = _rgb888(star[c])
    return im


def _rgb888(swapped: int) -> tuple[int, int, int]:
    v = ((swapped & 0xff) << 8) | (swapped >> 8)
    return (v >> 11) << 3, ((v >> 5) & 63) << 2, (v & 31) << 3


def _star_phase(png: Path, lfsr: int, set_a: int, set_b: int, index: dict[int, int]) -> int:
    """LFSR steps from the seed at the first visible pixel, as the snapshot shows the stars.

    The draw starts at m_lfsr (read before the snapshot) plus the pre-visible steps; the speed
    MAME used for this draw is not always the one in m_pre_vis_cycle_count at the read, so
    every speed is tried and the phase whose stars light the snapshot's pixels wins."""
    im = Image.open(png).convert("RGB")
    px = im.load()
    lit = {(x, y) for y in range(_STAR_LINES) for x in range(_STAR_X_LIMIT) if px[x, y] != (0, 0, 0)}
    shown_stars = [k for k, s, c in stars() if s in (set_a, set_b) and c]

    def hits(p: int) -> tuple[int, int]:
        n = shown = 0
        for k in shown_stars:
            d = (k - p) % _LFSR_PERIOD
            if d >= _STAR_LINES * _STAR_LINE or d % _STAR_LINE >= _STAR_X_LIMIT:
                continue
            shown += 1
            n += (d % _STAR_LINE, d // _STAR_LINE) in lit
        return n, shown

    base = index[lfsr]
    candidates = {(base + line * _STAR_LINE + x + d) % _LFSR_PERIOD
                  for line in _PRE_LINES for x in _PRE_X for d in range(-8, 9)}
    best = max(candidates, key=lambda p: hits(p)[0])
    n, shown = hits(best)
    assert n >= _MIN_STAR_HITS * shown, (png, n, shown)
    return best


def _crc(px, xs: range, y: int) -> int:
    return zlib.crc32(b"".join(rgb565_swapped(*px[x, y]).to_bytes(2, "little") for x in xs))


def _line_crcs(im: Image.Image) -> list[int]:
    assert im.size == (_WIDTH, _HEIGHT), im.size
    px = im.load()
    return [_crc(px, range(_RADAR_X), y) for y in range(_HEIGHT)]


def _band_crcs(im: Image.Image) -> list[int]:
    """The radar text blocks as the band shows them, black elsewhere, left of the map."""
    px = im.load()
    band = Image.new("RGB", (_MAP_X, _BAND_LINES))
    out = band.load()
    for src, rows, row, x0 in _HUD_BLOCKS:
        for y in range(8 * rows):
            for x in range(64):
                out[x0 + x, 8 * row + y] = px[_RADAR_X + x, 8 * src + y - _NATIVE_TOP]
    return [_crc(out, range(_MAP_X), y) for y in range(_BAND_LINES)]


def _dot_boxes(vram: bytes, regs: bytes) -> list[tuple[int, int]]:
    """Native (x, y) of each radar dot's 4 x 4 box (bosconian::drawDots)."""
    boxes = []
    for o in range(_FIRST_DOT, _DOTS):
        x = vram[_VRAM_DOTS + o] + ((~regs[o] & 1) << 8) - 2
        boxes.append((x, 251 - vram[_VRAM_ATTR + _VRAM_DOTS + o]))
    return boxes


def _map(im: Image.Image, boxes: list[tuple[int, int]]) -> tuple[list[list[int]], list[int]]:
    px = im.load()
    pixels, masks = [], []
    for my in range(_MAP_LINES // 2):
        ny = _MAP_TOP + 2 * my
        pixels.append([rgb565_swapped(*px[_RADAR_X + 2 * mx, ny - _NATIVE_TOP]) for mx in range(_MAP_COLS // 2)])
        masks.append(sum(1 << mx for mx in range(_MAP_COLS // 2)
                         if any(bx <= 224 + 2 * mx < bx + 4 and by <= ny < by + 4 for bx, by in boxes)))
    return pixels, masks


def _hexbytes(s: str) -> str:
    return ",".join(f"0x{s[i:i + 2]}" for i in range(0, len(s), 2))


def _main(cap: Path, out: Path) -> None:
    index = {}
    v = _LFSR_SEED
    for k in range(_LFSR_PERIOD):
        index[v] = k
        v = lfsr_next(v)
    states = sorted(cap.glob("frame_*.txt"))
    snaps = sorted((cap / "snap" / "bosco").glob("*.png"))
    assert len(snaps) == len(states), (len(snaps), len(states))

    lines = ["// Generated by romconv/dev/bosconian/video_fixture.py from MAME bosco",
             "// (video_fixture.lua): render input and snapshot line CRCs per frame.",
             f"// Panel: playfield columns 0-{_RADAR_X - 1}, HUD band left of x {_MAP_X}, map at half size.",
             "#include <stdint.h>", "",
             "struct MameFrame {", "  int frame;",
             "  uint8_t vram[0x1000];  // 8000-8fff",
             "  uint8_t regs[0x78];    // 9800-9877, last writes",
             "  uint8_t starsOn, setA, setB;",
             "  uint16_t starVisible;  // LFSR steps from the seed at the first visible pixel",
             f"  uint32_t line_crc[{_HEIGHT}];   // playfield lines, columns 0-{_RADAR_X - 1}",
             f"  uint32_t band_crc[{_BAND_LINES}];    // HUD band lines, columns 0-{_MAP_X - 1}",
             f"  uint16_t map[{_MAP_LINES // 2}][{_MAP_COLS // 2}];     // radar map, every second pixel and line",
             f"  uint32_t map_mask[{_MAP_LINES // 2}];   // bit x: a radar dot's box covers map[y][x]",
             "};", "",
             "static const MameFrame MAME_FRAMES[] = {"]
    for st, snap in zip(states, snaps):
        d = {}
        for line in st.read_text().splitlines():
            k, v = line.split()
            d[k] = v
        frame = int(st.stem.split("_")[1])
        on, sa, sb = (int(d[k]) for k in _STAR_ITEMS)
        phase = _star_phase(snap, int(d["m_lfsr"]), sa, sb, index) if on else 0
        im = _mame_star_fix(snap, phase, sa, sb) if on else Image.open(snap).convert("RGB")
        crcs = ",".join(f"0x{c:08x}" for c in _line_crcs(im))
        band = ",".join(f"0x{c:08x}" for c in _band_crcs(im))
        pixels, masks = _map(im, _dot_boxes(bytes.fromhex(d["vram"]), bytes.fromhex(d["regs"])))
        rows = ",".join("{" + ",".join(f"0x{p:04x}" for p in r) + "}" for r in pixels)
        mask = ",".join(f"0x{m:08x}" for m in masks)
        lines.append(f"  {{{frame},\n   {{{_hexbytes(d['vram'])}}},\n   {{{_hexbytes(d['regs'])}}},\n"
                     f"   {on}, {sa}, {sb}, {phase},\n   {{{crcs}}},\n   {{{band}}},\n"
                     f"   {{{rows}}},\n   {{{mask}}}}},")
    lines.append("};")
    lines.append(f"static const int MAME_MAP_X = {_MAP_X};")
    out.write_text("\n".join(lines) + "\n")
    print(f"{out}: {len(states)} frames")


if __name__ == "__main__":
    _main(Path(sys.argv[1]), Path(sys.argv[2]))
