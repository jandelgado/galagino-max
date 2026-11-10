"""Cut a menu logo (224 x 96) from a MAME title screen snapshot: the title
letters between two native rows, the uniform background around them made
transparent, scaled by the largest integer factor that fits, centered."""
from PIL import Image

_LOGO_W, _LOGO_H = 224, 96


def cut_logo(title: Image.Image, rows: tuple[int, int]) -> Image.Image:
    im = title.convert("RGB").crop((0, rows[0], title.width, rows[1]))
    ground = im.getpixel((0, 0))
    mask = Image.new("L", im.size, 0)
    px, m = im.load(), mask.load()
    for y in range(im.height):
        for x in range(im.width):
            m[x, y] = 0 if px[x, y] == ground else 255
    box = mask.getbbox()
    letters = im.crop(box).convert("RGBA")
    letters.putalpha(mask.crop(box))

    scale = max(1, min(_LOGO_W // letters.width, _LOGO_H // letters.height))
    letters = letters.resize((letters.width * scale, letters.height * scale), Image.NEAREST)
    logo = Image.new("RGBA", (_LOGO_W, _LOGO_H), (0, 0, 0, 0))
    logo.paste(letters, ((_LOGO_W - letters.width) // 2, (_LOGO_H - letters.height) // 2))
    return logo
