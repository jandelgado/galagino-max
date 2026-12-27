import struct

import pytest

from romconv.plan import objgraph
from romconv.plan.flashpick import Section

PROGBITS, SYMTAB, STRTAB, RELA, NOBITS, REL = 1, 2, 3, 4, 8, 9
WRITE, ALLOC, EXEC = 1, 2, 4
LOCAL, GLOBAL, WEAK = 0, 1, 2
UNDEF = 0


def _elf(sections, symbols=(), relocs=(), rela=False):
    """A relocatable ELF32 little endian object.

    sections: (name, type, flags, size), indexes from 1; symbols: (name,
    section index, binding), indexes from 1; relocs: (section index, symbol index).
    """
    strings = b"\0"

    def text(name):
        nonlocal strings
        strings += name.encode() + b"\0"
        return len(strings) - len(name) - 1

    symtab, strtab = len(sections) + 1, len(sections) + 2
    table = [(name, kind, flags, bytes(size if kind != NOBITS else 0), size, 0, 0) for name, kind, flags, size in sections]
    entries = b"".join(struct.pack("<IIIBBH", text(name) if name else 0, 0, 0, bind << 4, 0, shndx)
                       for name, shndx, bind in (("", UNDEF, LOCAL), *symbols))
    table.append((".symtab", SYMTAB, 0, entries, len(entries), strtab, 0))
    table.append((".strtab", STRTAB, 0, b"", 0, 0, 0))
    for section, symbol in relocs:
        entry = struct.pack("<II", 0, symbol << 8 | 2) + (bytes(4) if rela else b"")
        table.append((".rel", RELA if rela else REL, 0, entry, len(entry), symtab, section))
    names = [0] + [text(row[0]) for row in table]
    table[strtab - 1] = (".strtab", STRTAB, 0, strings, len(strings), 0, 0)

    body, headers = b"", [bytes(40)]
    for name, (_, kind, flags, data, size, link, info) in zip(names[1:], table):
        headers.append(struct.pack("<10I", name, kind, flags, 0, 52 + len(body), size, link, info, 4, 0))
        body += data
    head = struct.pack("<16sHHIIIIIHHHHHH", b"\x7fELF\x01\x01\x01", 1, 40, 1, 0, 0, 52 + len(body), 0, 52, 0, 0, 40,
                       len(headers), strtab)
    return head + body + b"".join(headers)


@pytest.mark.parametrize("rela", [False, True], ids=["arm-rel", "xtensa-rela"])
def test_references_follow_relocations(tmp_path, rela):
    a = _elf([(".text.f", PROGBITS, ALLOC | EXEC, 4), (".rodata.s", PROGBITS, ALLOC, 8)],
             symbols=[("", 2, LOCAL), ("f", 1, GLOBAL), ("g", UNDEF, GLOBAL), ("printf", UNDEF, GLOBAL)],
             relocs=[(1, 1), (1, 3), (1, 4)], rela=rela)
    b = _elf([(".text.g", PROGBITS, ALLOC | EXEC, 6)], symbols=[("g", 1, GLOBAL)])
    (tmp_path / "a.o").write_bytes(a)
    (tmp_path / "sub").mkdir()
    (tmp_path / "sub" / "b.obj").write_bytes(b)

    graph = objgraph.read(tmp_path)
    f, g = graph.symbols["f"], graph.symbols["g"]
    # f's string section and g in the other object; printf is defined nowhere
    assert graph.sections[f].refs == {(f[0], 2), g}
    assert graph.sections[g].refs == frozenset()


def test_same_local_name_stays_in_its_object(tmp_path):
    for name in ("a.o", "b.o"):
        (tmp_path / name).write_bytes(_elf([(".text.f", PROGBITS, ALLOC, 4), (".data.x", PROGBITS, ALLOC, 4)],
                                           symbols=[("x", 2, LOCAL)], relocs=[(1, 1)]))
    graph = objgraph.read(tmp_path)
    b = str(tmp_path / "b.o")
    assert graph.sections[(b, 1)].refs == {(b, 2)}
    assert graph.symbols == {}


def test_section_bytes(tmp_path):
    (tmp_path / "a.o").write_bytes(_elf([
        (".text.f", PROGBITS, ALLOC | EXEC, 100),
        (".data.d", PROGBITS, ALLOC | WRITE, 8),
        (".bss.b", NOBITS, ALLOC | WRITE, 32),
        (".dram1.c", PROGBITS, ALLOC, 16),          # ESP32: a constant kept in RAM
        (".debug_info", PROGBITS, 0, 999),
    ]))
    o = str(tmp_path / "a.o")
    assert objgraph.read(tmp_path).sections == {
        (o, 1): Section(flash=100, dram=0, refs=frozenset()),
        (o, 2): Section(flash=8, dram=8, refs=frozenset()),
        (o, 3): Section(flash=0, dram=32, refs=frozenset()),
        (o, 4): Section(flash=16, dram=16, refs=frozenset()),
    }


def test_first_weak_definition_wins(tmp_path):
    # an inline function in many objects is linked once
    for name in ("b.o", "a.o"):
        (tmp_path / name).write_bytes(_elf([(".text.f", PROGBITS, ALLOC, 4)], symbols=[("f", 1, WEAK)]))
    assert objgraph.read(tmp_path).symbols == {"f": (str(tmp_path / "a.o"), 1)}


def test_strong_definition_replaces_a_weak_one(tmp_path):
    # a default handler (weak) and the driver's own
    (tmp_path / "a.o").write_bytes(_elf([(".text.f", PROGBITS, ALLOC, 4)], symbols=[("f", 1, WEAK)]))
    (tmp_path / "b.o").write_bytes(_elf([(".text.f", PROGBITS, ALLOC, 9)], symbols=[("f", 1, GLOBAL)]))
    (tmp_path / "c.o").write_bytes(_elf([(".text.f", PROGBITS, ALLOC, 4)], symbols=[("f", 1, WEAK)]))
    assert objgraph.read(tmp_path).symbols == {"f": (str(tmp_path / "b.o"), 1)}


@pytest.mark.parametrize("name", [".init_array.00100", ".ctors.65435"], ids=["arm", "xtensa"])
def test_constructors(tmp_path, name):
    (tmp_path / "a.o").write_bytes(_elf([(".text.f", PROGBITS, ALLOC, 4), (name, PROGBITS, ALLOC | WRITE, 4)]))
    assert objgraph.read(tmp_path).constructors == [(str(tmp_path / "a.o"), 2)]


def test_lto_object_is_an_error(tmp_path):
    (tmp_path / "a.o").write_bytes(_elf([(".gnu.lto_.decls", PROGBITS, 0, 4)]))
    with pytest.raises(ValueError, match=r"a\.o.*LTO"):
        objgraph.read(tmp_path)


@pytest.mark.parametrize("data", [b"", b"!<arch>\n", b"\x7fELF\x02\x01" + bytes(60)], ids=["empty", "archive", "elf64"])
def test_foreign_file_is_an_error(tmp_path, data):
    (tmp_path / "a.o").write_bytes(data)
    with pytest.raises(ValueError, match=r"a\.o"):
        objgraph.read(tmp_path)


def test_no_objects_is_an_error(tmp_path):
    with pytest.raises(ValueError, match="no objects"):
        objgraph.read(tmp_path)
