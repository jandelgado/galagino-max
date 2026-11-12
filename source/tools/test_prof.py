import unittest

from tools import prof


class ParseTest(unittest.TestCase):
    LINES = ["@prof ok",
             "@prof video samples=100 idle=40 outside=1 dropped=2",
             "@prof video 400d1000:30 40081040:20",
             "@prof video 400d1040:7",
             "@prof emulation samples=5 idle=5 outside=0 dropped=0",
             "@prof end"]

    def test_cores(self):
        cores = prof.parse(self.LINES)
        v = cores["video"]
        self.assertEqual((100, 40, 1, 2), (v.samples, v.idle, v.outside, v.dropped))
        self.assertEqual({0x400d1000: 30, 0x40081040: 20, 0x400d1040: 7}, v.buckets)
        self.assertEqual({}, cores["emulation"].buckets)


class SymbolsTest(unittest.TestCase):
    NM = ("400d1000 00000030 T render(int)\n"
          "400d1030 00000050 t mix\n"
          "3ffb0000 00000004 B data\n"
          "400d2000 T no_size\n")

    def test_text_symbols_with_size(self):
        self.assertEqual([(0x400d1000, 0x30, "render(int)"), (0x400d1030, 0x50, "mix")],
                         prof.text_symbols(self.NM))

    def test_bucket_hits_split_by_overlap(self):
        symbols = prof.text_symbols(self.NM)
        # bucket 400d1000..103f: 48 bytes render, 16 bytes mix
        by_name = prof.by_symbol({0x400d1000: 64, 0x400d1040: 10}, symbols)
        self.assertAlmostEqual(48, by_name["render(int)"])
        self.assertAlmostEqual(16 + 10, by_name["mix"])

    def test_unknown_code(self):
        by_name = prof.by_symbol({0x40000400: 5}, prof.text_symbols(self.NM))
        self.assertEqual({prof.UNKNOWN: 5}, by_name)


class HotSetTest(unittest.TestCase):
    def test_bytes_for_share(self):
        buckets = {0x400d0000: 90, 0x400d0040: 6, 0x400d0080: 3, 0x400d00c0: 1}
        self.assertEqual(64, prof.hot_bytes(buckets, 0.90))
        self.assertEqual(128, prof.hot_bytes(buckets, 0.95))
        self.assertEqual(256, prof.hot_bytes(buckets, 1.0))
        self.assertEqual(0, prof.hot_bytes({}, 0.9))

    def test_region(self):
        regions = [("iram", 0x40080000, 0x400a0000), ("flash", 0x400d0000, 0x40400000)]
        self.assertEqual("iram", prof.region(0x40081000, regions))
        self.assertEqual("flash", prof.region(0x400d0000, regions))
        self.assertEqual("rom", prof.region(0x40001000, regions))


if __name__ == "__main__":
    unittest.main()
