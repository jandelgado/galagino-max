import random
import re
import struct

import pytest

from romconv.core.errors import ConversionError
from romconv.core.header import HeaderWriter
from romconv.core.manifest import Manifest
from romconv.emit.lzma import lzma_decompress
from romconv.gfx.cells import cell_words, emit_cells


def _decode(words, w, h, bpp):
    """Pens of one element back from its words: blit's reading of a cell."""
    bits = 2 if bpp == 2 else 4
    per_row = w // 8
    return [[(words[y * per_row + x // 8] >> (bits * (x % 8))) & ((1 << bits) - 1)
             for x in range(w)] for y in range(h)]


def _tiles(n, w, h, bpp, seed=1):
    rnd = random.Random(seed)
    return [[[rnd.randrange(1 << bpp) for _ in range(w)] for _ in range(h)] for _ in range(n)]


def _emit(tmp_path, *args, **kw):
    f = HeaderWriter(tmp_path / "foo" / "x.h", "foo", None, None, Manifest())
    with f:
        size = emit_cells(f, *args, **kw)
    return f.path.read_text(), size


@pytest.mark.parametrize("w, h, bpp", [(8, 8, 2), (16, 16, 2), (8, 8, 3), (32, 32, 3), (16, 16, 4)])
def test_cells_decode_back_to_pens(w, h, bpp):
    for tile in _tiles(4, w, h, bpp):
        words = cell_words(tile, bpp)
        assert len(words) == h * w // 8
        assert _decode(words, w, h, bpp) == tile


def test_pixel_0_in_lowest_bits():
    row = [3, 0, 0, 0, 0, 0, 0, 1]
    assert cell_words([row] * 8, 2)[0] == 0x4003
    row = [7, 0, 0, 0, 0, 0, 0, 5]
    assert cell_words([row] * 8, 3)[0] == 0x50000007


@pytest.mark.parametrize("bpp, ctype, fmt", [(2, "unsigned short", "<H"), (3, "uint32_t", "<L")])
def test_emit_compressed_round_trip(tmp_path, bpp, ctype, fmt):
    tiles = _tiles(3, 16, 16, bpp)
    out, size = _emit(tmp_path, "_t", tiles, bpp)
    raw = lzma_decompress(bytes(int(x, 16) for x in re.findall(
        r"0x[0-9A-F]{2}", re.search(r"_t_packed\[\] = \{(.*?)\};", out, re.S).group(1))))
    n = 32
    words = list(struct.unpack(f"<{len(raw) // struct.calcsize(fmt)}{fmt[1]}", raw))
    assert size == len(raw)
    assert [_decode(words[i * n:(i + 1) * n], 16, 16, bpp) for i in range(3)] == tiles
    assert f"FlashAsset<{ctype}[{n}], COMPRESSED> _t_blob" in out


def test_emit_plain(tmp_path):
    out, size = _emit(tmp_path, "_t", _tiles(2, 8, 8, 2), 2, plain=True)
    assert size == 2 * 8 * 2
    assert "static const unsigned short _t_data[][8]" in out
    assert "FlashAsset<unsigned short[8], PLAIN> _t_blob = { _t_data, 2 }" in out


@pytest.mark.parametrize("tiles, bpp", [
    ([[[0] * 8] * 8], 1),
    ([[[0] * 12] * 8], 2),
    ([[[0] * 8] * 8, [[0] * 16] * 16], 2),
    ([[[4] * 8] * 8], 2),
])
def test_rejects_what_cells_cannot_hold(tmp_path, tiles, bpp):
    with pytest.raises(ConversionError):
        _emit(tmp_path, "_t", tiles, bpp)
