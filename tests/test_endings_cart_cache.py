"""endings_cmp's kept cartridge runs: one that was stopped half way is neither kept nor believed."""
import json
import os
import sys
import tempfile
import unittest
from pathlib import Path
from unittest import mock

sys.path.insert(0, str(Path(__file__).resolve().parent.parent / "tools"))
import endings_cmp as E  # noqa: E402


class CartridgeCache(unittest.TestCase):
    def setUp(self):
        folder = tempfile.TemporaryDirectory()
        self.addCleanup(folder.cleanup)
        self.state = os.path.join(folder.name, "state")
        Path(self.state).write_bytes(b"state")
        self.cache = os.path.join(folder.name, "cart")
        for name, value in (("CACHE", self.cache), ("CT", self.state)):
            patch = mock.patch.object(E, name, value)
            patch.start()
            self.addCleanup(patch.stop)

    def ask(self, made):
        with mock.patch.object(E, "cart_run", return_value=({n: "h" for n in range(1, made + 1)}, [(0, "052")])) as run:
            return E.cart_hashes(self.state, {}, [], 5)[0], run.call_count

    def test_a_run_stopped_half_way_is_not_kept(self):
        with self.assertRaises(SystemExit):
            self.ask(3)
        self.assertEqual(self.ask(5), ({n: "h" for n in range(1, 6)}, 1))
        self.assertEqual(self.ask(5)[1], 0)                                 # the whole one is

    def test_a_short_one_kept_before_is_made_again(self):
        self.ask(5)
        kept, = Path(self.cache).iterdir()
        kept.write_text(json.dumps({"got": {"1": "h"}, "locs": []}))
        self.assertEqual(self.ask(5), ({n: "h" for n in range(1, 6)}, 1))


if __name__ == "__main__":
    unittest.main()
