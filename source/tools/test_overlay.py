import tempfile
import unittest
from pathlib import Path

from tools import overlay as o

FILES = {
    "machines/machineBase.h": "enum {\n  MCH_MENU = 0,\n  MCH_A,\n  MCH_B,\n  MCH_C,\n  MCH_SELFTEST,\n};\n",
    "machines/a/a.h": '#include "../board/board.h"\nuint8_t machineType() override { return MCH_A; }\n',
    "machines/a/a.cpp": "",
    "machines/b/b.h": '#include "../a/a.h"\n#include "../namco54/n.h"\nuint8_t machineType() override { return MCH_B; }\n',
    "machines/b/b.cpp": "",
    "machines/board/board.h": '#include "../../cpus/z80/Z80.h"\n',
    "machines/board/board.cpp": "",
    "machines/polepos/c.h": '#include "../machineBase.h"\n#include "../namco54/n.h"\nuint8_t machineType() override { return MCH_C; }\n',
    "machines/polepos/c.cpp": "",
    "machines/menu/menu.cpp": '#include "../a/a.h"\n',
    "machines/namco54/n.h": "const uint8_t *program();\n",
    "machines/shared.cpp": "",
    "cpus/z8002/z8002.cpp": "",
    "cpus/z80/Z80.c": "",
}


class Overlay(unittest.TestCase):
    def setUp(self):
        tmp = tempfile.TemporaryDirectory()
        self.addCleanup(tmp.cleanup)
        self.src = Path(tmp.name)
        for name, text in FILES.items():
            (self.src / name).parent.mkdir(parents=True, exist_ok=True)
            (self.src / name).write_text(text)
        self.groups = o._groups(self.src)

    def test_directories_that_include_each_other_are_one_group(self):  # a resident one joins none
        self.assertEqual(self.groups, {"a": ["a", "b", "board"], "polepos": ["polepos"]})

    def test_hidden_directory_is_no_group(self):
        (self.src / "machines/.claude").mkdir()
        self.assertEqual(sorted(o._groups(self.src)), ["a", "polepos"])

    def test_types_map_to_their_group(self):
        self.assertEqual(o._types(self.src, self.groups), {"MCH_A": "a", "MCH_B": "a", "MCH_C": "polepos"})

    def test_sources_of_machines_and_exclusive_cores_only(self):
        self.assertEqual(o._source_groups(self.src, self.groups), {
            "machines/a/a.cpp": "a", "machines/b/b.cpp": "a", "machines/board/board.cpp": "a",
            "machines/polepos/c.cpp": "polepos", "cpus/z8002/z8002.cpp": "polepos"})

    def test_type_without_a_class_fails(self):
        (self.src / "machines/polepos/c.h").write_text("")
        with tempfile.TemporaryDirectory() as out, self.assertRaisesRegex(o.OverlayError, "MCH_C"):
            o._generate(self.src, out)

    def test_generates_section_per_group(self):
        with tempfile.TemporaryDirectory() as out:
            o._generate(self.src, out)
            self.assertIn(".ovl_polepos { *(.ovl.polepos)", (Path(out) / "overlay.ld").read_text())
            self.assertIn("{MCH_B, __load_start_ovl_a, __load_stop_ovl_a}", (Path(out) / "overlay_table.cpp").read_text())
            self.assertIn('${SRC}/cpus/z8002/z8002.cpp', (Path(out) / "overlay.cmake").read_text())

    def test_real_tree_covers_every_machine(self):
        with tempfile.TemporaryDirectory() as out:
            o._generate(Path(o.__file__).parent.parent / "src", out)


class Check(unittest.TestCase):
    SYMBOLS = {"draw": "a", "tick": "polepos"}

    def test_symbols_of_the_elf(self):
        self.assertEqual(o._overlay_symbols(
            "20040000 g     F .ovl_a\t00000010 draw\n20000000 g     F .data\t00000010 run\n"), {"draw": "a"})

    def test_linker_symbols_are_no_game_code(self):
        self.assertEqual(o._overlay_symbols(
            "20040000 g       .ovl_a\t00000000 __ovl_start\n20040000 g     F .ovl_a\t00000010 draw\n"),
            {"draw": "a"})

    def test_own_group_may_refer(self):
        self.assertEqual(o._violations(self.SYMBOLS, [("machines/a/a.cpp", "a", "         U draw\n")]), [])

    def test_resident_reference_fails(self):
        self.assertEqual(o._violations(self.SYMBOLS, [("main.cpp", None, "         U draw\n")]), ["main.cpp -> draw (a)"])

    def test_other_group_fails(self):
        self.assertEqual(len(o._violations(self.SYMBOLS, [("machines/a/a.cpp", "a", "         U tick\n")])), 1)

    def test_weak_definition_outside_fails(self):
        self.assertEqual(len(o._violations(self.SYMBOLS, [("main.cpp", None, "00000000 W draw\n")])), 1)

    def test_unrelated_reference_passes(self):
        self.assertEqual(o._violations(self.SYMBOLS, [("main.cpp", None, "         U run\n")]), [])


if __name__ == "__main__":
    unittest.main()
