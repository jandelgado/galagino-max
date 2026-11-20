"""Cut the Pole Position II menu logo (logos/polepos2.png, 224 x 96) from MAME's
title screen.

title: polepos2 snapshot of attract frame 420 (MAME -snapshot at 60-frame
steps), 256 x 224. The title stacks "POLE", "POSITION" and the "II" emblem,
107 rows: too tall for 96. The logo puts the emblem right of the two words
(168 + 2 + 54 = 224 columns), the sand ground transparent.
Not tracked (MAME capture).

usage: uv run python -m dev.polepos2.logo <title.png> ../logos/polepos2.png
"""
import sys
from pathlib import Path

from PIL import Image

_LOGO_W, _LOGO_H = 224, 96
_WORDS = (44, 42, 212, 104)     # native box of "POLE" over "POSITION"
_EMBLEM = (101, 104, 155, 149)  # the "II" emblem below them
_GAP = 2


def _transparent(im: Image.Image, ground: tuple[int, int, int]) -> Image.Image:
    out = im.convert("RGBA")
    out.putdata([(r, g, b, 0) if (r, g, b) == ground else (r, g, b, 255) for r, g, b, _ in out.getdata()])
    return out


def _logo(title: Image.Image) -> Image.Image:
    title = title.convert("RGB")
    ground = title.getpixel((0, 0))
    words = _transparent(title.crop(_WORDS), ground)
    emblem = _transparent(title.crop(_EMBLEM), ground)
    logo = Image.new("RGBA", (_LOGO_W, _LOGO_H), (0, 0, 0, 0))
    logo.alpha_composite(words, (0, (_LOGO_H - words.height) // 2))
    logo.alpha_composite(emblem, (words.width + _GAP, (_LOGO_H - emblem.height) // 2))
    return logo


def _main(title: Path, out: Path) -> None:
    logo = _logo(Image.open(title))
    logo.save(out)
    print(f"{out}: {logo.size}")


if __name__ == "__main__":
    _main(Path(sys.argv[1]), Path(sys.argv[2]))
