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


if __name__ == "__main__":
    unittest.main()
