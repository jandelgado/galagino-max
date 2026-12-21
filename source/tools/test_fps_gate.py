import argparse
import unittest

from tools import fps_gate as gate


class NamesTest(unittest.TestCase):
    def test_menu_order_reads_only_the_table(self):
        src = ("#ifdef GAME_OTHER\n#endif\nconstexpr machineInfo machines[] = {\n"
               "#ifdef GAME_PACMAN\n#ifdef LED_PIN\n#endif\n#endif\n#ifdef GAME_1942\n#endif\n};\n")
        self.assertEqual(["pacman", "1942"], gate.menu_order(src))


class StatsTest(unittest.TestCase):
    def test_parse(self):
        core, s = gate.Stats.parse("@perf video frames=5 max=13400 hist=0:2,1:1,53:2\n")
        self.assertEqual("video", core)
        self.assertEqual(5, s.frames)
        self.assertEqual(13.4, s.max_ms)
        self.assertEqual({0: 2, 1: 1, 53: 2}, s.hist)

    def test_parse_empty_and_other_lines(self):
        _, s = gate.Stats.parse("@perf emulation frames=0 max=0 hist=")
        self.assertEqual({}, s.hist)
        self.assertEqual(0.0, s.percentile(99))
        self.assertEqual((None, None), gate.Stats.parse("@info games=3 game=1"))

    def test_percentile_is_bucket_upper_edge(self):
        s = gate.Stats(100, 14000, {40: 98, 55: 1, 56: 1})
        self.assertEqual(10.25, s.percentile(50))
        self.assertEqual(14.0, s.percentile(99))
        self.assertEqual(14.25, s.percentile(100))

    def test_over_budget_counts_whole_buckets_above(self):
        s = gate.Stats(10, 17000, {63: 4, 64: 3, 79: 3})
        self.assertEqual(6, s.over(16.0))

    def test_passes(self):
        good = gate.Stats(100, 13600, {53: 99, 54: 1})
        self.assertTrue(good.passes(16.0, 14.5))
        slow = gate.Stats(100, 15000, {53: 90, 59: 10})
        self.assertFalse(slow.passes(16.0, 14.5))
        spike = gate.Stats(1000, 20000, {53: 999, 79: 1})
        self.assertFalse(spike.passes(16.0, 14.5))
        self.assertFalse(gate.Stats(0, 0, {}).passes(16.0, 14.5))


class MarkdownTest(unittest.TestCase):
    ARGS = argparse.Namespace(budget_ms=16.0, emulation_budget_ms=16.67, threshold_ms=14.5,
                              seconds=90, warmup=4, sound=False)

    def test_row(self):
        stats = {"video": gate.Stats(100, 13400, {52: 99, 53: 1}),
                 "emulation": gate.Stats(100, 17000, {20: 99, 67: 1})}
        self.assertEqual("| gorf | 13.25 | 13.25 | 13.40 | 0 | 5.25 | 5.25 | 17.00 | 1 | FAIL, late unpack |",
                         gate.markdown_row("gorf", (stats, [8192]), self.ARGS))

    def test_row_without_a_core(self):
        stats = {"video": gate.Stats(100, 13400, {52: 100})}
        self.assertEqual("| menu | 13.25 | 13.25 | 13.40 | 0 | - | - | - | - | FAIL |",
                         gate.markdown_row("menu", (stats, []), self.ARGS))

    def test_page_names_the_run(self):
        page = gate.markdown("azdelivery-local", self.ARGS, ["| a |"], "2026-11-12")
        self.assertIn("# Frame times: azdelivery-local", page)
        self.assertIn("2026-11-12, silent attract, 90 s per game after a 4 s warmup", page)
        self.assertTrue(page.endswith("| a |\n"))


class _FakeLink:
    def __init__(self, game):
        self.calls = []
        self.game = game

    def command(self, text, done, timeout=None):
        self.calls.append(text)
        return [text]

    def listen(self, seconds):
        self.calls.append(f"listen {seconds:g}")
        return []

    def perf(self):
        self.calls.append("perf")
        return {}

    def info(self):
        return 1, self.game


class MeasureTest(unittest.TestCase):
    # a host that stops reading lets the device's USB buffer fill: it drops
    # the rest of a line and the next reply glues to it
    def test_reads_through_the_warmup(self):
        link = _FakeLink(3)
        gate.measure(link, 3, argparse.Namespace(warmup=4, seconds=30))
        self.assertEqual(link.calls, ["@game 3", "listen 4", "perf", "listen 30", "perf"])


if __name__ == "__main__":
    unittest.main()
