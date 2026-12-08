"""Integration tests for the compiled C++ CLI (Python 3 standard library)."""
from pathlib import Path
import subprocess
import sys
import tempfile
import unittest

BINARY = str(Path(sys.argv.pop(1)).resolve())
EXAMPLES = Path(__file__).parent / "examples"
NAMES = ("old", "new", "mapping", "trips")


class Audit(unittest.TestCase):
    def run_case(self, code, **changes):
        with tempfile.TemporaryDirectory() as tmp:
            paths = []
            for name in NAMES:
                text = (EXAMPLES / (name + ".tsv")).read_text(encoding="utf-8")
                path = Path(tmp) / (name + ".tsv")
                path.write_bytes(changes.get(name, lambda v: v)(text).encode("utf-8"))
                paths.append(path)
            p = subprocess.run([BINARY, *paths], capture_output=True, text=True, timeout=5)
        self.assertEqual(p.returncode, code, (p.stdout, p.stderr))
        if code:
            self.assertEqual(p.stdout, "")
        else:
            self.assertEqual(p.stderr, "")
        return p

    def test_seed_rewrites_and_preserves(self):
        p = self.run_case(0)
        self.assertIn("Green-out\t10\tC-north\tHub-A\t0\n", p.stdout)
        self.assertIn("Green-out\t20\tMuseum\tMuseum\t0\n", p.stdout)
        self.assertEqual(len(p.stdout.splitlines()), 5)

    def test_missing_and_retired(self):
        p = self.run_case(1, mapping=lambda s: s.replace("C-north\tHub-A\n", ""),
                          trips=lambda s: s + "X\t10\tOld-Depot\t0\n")
        self.assertIn("C-north has no replacement", p.stderr)
        self.assertIn("Old-Depot is retired but still referenced", p.stderr)

    def test_wrong_station(self):
        p = self.run_case(1, new=lambda s: s.replace("Hub-A\tCentral-Hub", "Hub-A\tMuseum"))
        self.assertIn("under the wrong station", p.stderr)

    def test_direction_change(self):
        p = self.run_case(1, new=lambda s: s.replace("Hub-A\tCentral-Hub\t0", "Hub-A\tCentral-Hub\t1"))
        self.assertIn("changes platform direction", p.stderr)

    def test_ambiguous_merge_into_unchanged_id(self):
        p = self.run_case(1, mapping=lambda s: s.replace("Old-Depot\t-", "Old-Depot\tMuseum"))
        self.assertIn("target Museum would merge: Museum, Old-Depot", p.stderr)

    def test_unsafe_parent_blocks_child(self):
        p = self.run_case(1, mapping=lambda s: s.replace("Old-Depot\t-", "Old-Depot\tCentral-Hub"))
        self.assertIn("stop C-north: parent station replacement is unsafe", p.stderr)

    def test_wrong_level(self):
        p = self.run_case(1, mapping=lambda s: s.replace("Old-Depot\t-", "Old-Depot\tHub-A"))
        self.assertIn("station/platform level changes", p.stderr)

    def test_orphaned_old_trip_reference(self):
        p = self.run_case(1, trips=lambda s: s.replace("C-north", "c-NORTH"))
        self.assertIn("does not exist in old stop index: c-NORTH", p.stderr)

    def test_duplicate_maps_and_trip_sequences(self):
        self.assertIn("multiple decisions", self.run_case(2, mapping=lambda s: s + "C-north\t-\n").stderr)
        self.assertIn("duplicate sequence", self.run_case(2, trips=lambda s: s.replace("Green-out\t20", "Green-out\t10")).stderr)

    def test_malformed_feed_and_nested_station(self):
        self.assertIn("wrong column count", self.run_case(2, trips=lambda s: s + "broken\n").stderr)
        self.assertIn("top-level", self.run_case(2, new=lambda s: s + "Level-3\tHub-A\t*\n").stderr)

    def test_unknown_call_uses_trip_direction(self):
        p = self.run_case(1, trips=lambda s: s.replace("C-north\t0", "C-south\t*"))
        self.assertIn("call direction conflicts", p.stderr)

    def test_conflicting_trip_directions(self):
        p = self.run_case(1, trips=lambda s: s.replace("Green-out\t20\tMuseum\t0", "Green-out\t20\tMuseum\t1"))
        self.assertIn("inconsistent direction", p.stderr)

    def test_crlf_and_reordering(self):
        def changed(s):
            first, *data = s.splitlines()
            return "\r\n".join([first, *reversed(data)]) + "\r\n"
        self.assertEqual(self.run_case(0, trips=changed).stdout, self.run_case(0).stdout)


if __name__ == "__main__":
    unittest.main()
