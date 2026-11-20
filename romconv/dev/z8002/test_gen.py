"""Tests of the Z8002 core generator (run: uv run pytest dev/z8002 -q).

They live here because romconv/tests may not import dev (test_layering)."""
from pathlib import Path

import pytest

from dev.z8002 import gen
from romconv.core.errors import ConversionError

_TRACKED = Path(__file__).resolve().parents[3] / "source" / "src" / "cpus" / "z8002"


def test_fetch_rejects_wrong_sha256(tmp_path):
    name = next(iter(gen.FILES))
    (tmp_path / name).write_bytes(b"not the pinned file\n")
    with pytest.raises(ConversionError, match="sha256"):
        gen._fetch(name, tmp_path)


def test_handler_names_from_table():
    table = (
        "const z8002_device::Z8000_init z8002_device::table[] = {\n"
        "\t{ 0x0000, 0xffff,  1, 1,   4, &z8002_device::zinvalid },\n"
        "\t{ 0x0000, 0x000f,  1, 2,   7, &z8002_device::Z00_0000_dddd_imm8 },\n"
        "\t{ 0xf000, 0xf07f,  1, 1,  11, &z8002_device::ZF_dddd_0dsp7 },\n"
        "\t{ 0xf100, 0xf17f,  1, 1,  11, &z8002_device::ZF_dddd_0dsp7 },\n"
    )
    assert gen._handler_names(table) == ["zinvalid", "Z00_0000_dddd_imm8", "ZF_dddd_0dsp7"]


def test_hot_handlers_get_the_fast_attribute():
    table = ("\t{ 0x0000, 0xffff,  1, 1,   4, &z8002_device::zinvalid },\n"
             "\t{ 0x2100, 0x210f,  1, 2,   7, &z8002_device::Z21_0000_dddd_imm16 },\n")
    decl = gen._declarations(table, {"Z21_0000_dddd_imm16"})
    assert "void zinvalid();" in decl
    assert "Z8002_FAST void Z21_0000_dddd_imm16();" in decl


def test_hot_list_rejects_unknown_handlers():
    table = "\t{ 0x0000, 0xffff,  1, 1,   4, &z8002_device::zinvalid },\n"
    with pytest.raises(ConversionError, match="Z99_typo"):
        gen._declarations(table, {"Z99_typo"})


def test_hot_list_reads_names_and_skips_comments(tmp_path):
    hot = tmp_path / "hot.txt"
    hot.write_text("# comment\nZ21_0000_dddd_imm16  # LD R,#imm\n\nzinvalid\n")
    assert gen._hot_list(hot) == {"Z21_0000_dddd_imm16", "zinvalid"}


def test_generate_reproduces_tracked_files(tmp_path):
    if not all((gen.CACHE / name).exists() for name in gen.FILES):
        pytest.skip("upstream cache empty: run uv run python -m dev.z8002.gen once")
    gen.generate(gen.CACHE, tmp_path)
    outputs = sorted(p.name for p in tmp_path.iterdir())
    assert outputs == sorted(gen.OUTPUTS)
    for name in gen.OUTPUTS:
        assert (tmp_path / name).read_bytes() == (_TRACKED / name).read_bytes(), name
