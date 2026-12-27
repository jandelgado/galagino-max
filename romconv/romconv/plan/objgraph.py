"""The reference graph of a compiled firmware, for flashpick: every function
and data object with its bytes and the sections it references.

Reads the ELF32 relocatable objects (*.o, *.obj) themselves, so any
toolchain's objects work (Xtensa, Arm). They need -ffunction-sections
-fdata-sections and no LTO: one section per function or object.

    a.o  .text.f --reloc--> symbol g --> b.o .text.g
"""
import collections
import struct
from dataclasses import dataclass
from pathlib import Path

from romconv.plan.flashpick import Section

# ELF specification: e_ident, section header fields, types and flags
_IDENT = b"\x7fELF\x01\x01"          # magic, 32 bit, little endian
_EHDR_SIZE = 52
_SHDR = struct.Struct("<10I")
_SYM = struct.Struct("<IIIBBH")
_REL = struct.Struct("<2I")
_RELA = struct.Struct("<3I")
_SHT_SYMTAB, _SHT_RELA, _SHT_NOBITS, _SHT_REL = 2, 4, 8, 9
_SHF_WRITE, _SHF_ALLOC = 1, 2
_SHN_UNDEF, _SHN_LORESERVE = 0, 0xff00
_STB_LOCAL, _STB_WEAK = 0, 2

_SUFFIXES = (".o", ".obj")
_LTO = ".gnu.lto_"
_CONSTRUCTORS = (".init_array", ".ctors")   # Arm, Xtensa
_RAM_CONSTANTS = ".dram"             # ESP32: read-only data the linker script puts in RAM


@dataclass(frozen=True)
class _ObjectGraph:
    sections: dict       # (object path, section index) -> Section
    symbols: dict        # global name -> its section, as linked: a strong definition, else the first weak one
    constructors: list   # sections of the static constructors


@dataclass(frozen=True)
class _Header:
    name: str
    kind: int
    flags: int
    offset: int
    size: int
    link: int
    info: int


def _string(data, offset):
    return data[offset:data.index(b"\0", offset)].decode()


def _headers(path, data):
    if len(data) < _EHDR_SIZE or not data.startswith(_IDENT):
        raise ValueError(f"{path}: not an ELF32 little endian object")

    table, = struct.unpack_from("<I", data, 32)
    count, names = struct.unpack_from("<HH", data, 48)
    rows = [_SHDR.unpack_from(data, table + i * _SHDR.size) for i in range(count)]
    headers = [_Header(_string(data, rows[names][4] + r[0]), r[1], r[2], r[4], r[5], r[6], r[7]) for r in rows]

    if any(h.name.startswith(_LTO) for h in headers):
        raise ValueError(f"{path}: LTO object, its functions have no sections: compile without LTO")
    return headers


def _symbols(data, headers):
    """[(global name or None, section index or None, weak)] of the symbol table."""
    table = next((h for h in headers if h.kind == _SHT_SYMTAB), None)
    if table is None:
        return []

    strings = headers[table.link].offset
    out = []
    for name, _, _, info, _, shndx in _SYM.iter_unpack(data[table.offset:table.offset + table.size]):
        binding = info >> 4
        defined = _SHN_UNDEF < shndx < _SHN_LORESERVE
        out.append((None if binding == _STB_LOCAL else _string(data, strings + name), shndx if defined else None,
                    binding == _STB_WEAK))
    return out


def _references(data, headers):
    """(section index, symbol index) of every relocation."""
    for h in headers:
        if h.kind not in (_SHT_REL, _SHT_RELA):
            continue
        entry = _RELA if h.kind == _SHT_RELA else _REL
        for fields in entry.iter_unpack(data[h.offset:h.offset + h.size]):
            yield h.info, fields[1] >> 8


def _bytes(header):
    """(flash, dram) of one section; initialized data costs both."""
    ram = header.flags & _SHF_WRITE or header.name.startswith(_RAM_CONSTANTS)
    return 0 if header.kind == _SHT_NOBITS else header.size, header.size if ram else 0


def read(objdir: Path) -> _ObjectGraph:
    """The graph of all objects below objdir."""
    paths = sorted(p for p in Path(objdir).rglob("*") if p.suffix in _SUFFIXES)
    if not paths:
        raise ValueError(f"{objdir}: no objects")

    sizes, strong, weak, constructors, pending = {}, {}, {}, [], []
    for path in paths:
        o, data = str(path), path.read_bytes()
        headers = _headers(o, data)
        for i, h in enumerate(headers):
            if not h.flags & _SHF_ALLOC:
                continue
            sizes[(o, i)] = _bytes(h)
            if h.name.startswith(_CONSTRUCTORS):
                constructors.append((o, i))

        table = _symbols(data, headers)
        for name, index, is_weak in table:
            if name is not None and index is not None:
                (weak if is_weak else strong).setdefault(name, (o, index))
        pending += [((o, source), table[symbol][0], (o, table[symbol][1])) for source, symbol in _references(data, headers)]

    # names resolve once every object is read
    symbols = weak | strong
    refs = collections.defaultdict(set)
    for source, name, own in pending:
        target = own if name is None else symbols.get(name)
        if target in sizes:
            refs[source].add(target)
    sections = {key: Section(flash=flash, dram=dram, refs=frozenset(refs[key])) for key, (flash, dram) in sizes.items()}
    return _ObjectGraph(sections, symbols, constructors)
