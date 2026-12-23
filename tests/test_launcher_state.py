import sys
from pathlib import Path
import tempfile
import unittest

ROOT = Path(__file__).resolve().parents[1]
sys.path.insert(0, str(ROOT / "tools"))
import afs
import launcher_state as state


class LauncherStateTests(unittest.TestCase):
    def setUp(self):
        self.temp = tempfile.TemporaryDirectory(dir=ROOT / "build")
        self.addCleanup(self.temp.cleanup)
        self.root = Path(self.temp.name)
        self.state = self.root / "state"

    def image(self, name, tree):
        path = self.root / name
        state.write_tree(path, tree, 8 * 1024 * 1024)
        return path

    def test_upgrade_preserves_guest_files_and_new_programs(self):
        old = {"terminal": b"old", "notes": None, "notes/a": b"before",
               "remove": b"old", "index.html": b"old page"}
        first, _ = state.prepare(self.state, self.image("old.afs", old))
        guest = {"terminal": b"modified program", "notes": None,
                 "notes/a": b"edited", "notes/new": b"new", "index.html": b"old page"}
        first.unlink()
        state.write_tree(first, guest, 8 * 1024 * 1024)
        same, _ = state.prepare(self.state, self.root / "old.afs")
        self.assertEqual(same, first)
        fresh = dict(old, terminal=b"new program", **{"index.html": b"new page"})
        upgraded, skipped = state.prepare(self.state, self.image("new.afs", fresh))
        self.assertNotEqual(upgraded, first)
        self.assertEqual(skipped, ["terminal"])
        self.assertEqual(state.read_tree(upgraded),
                         {"terminal": b"new program", "notes": None,
                          "notes/a": b"edited", "notes/new": b"new", "index.html": b"new page"})
        self.assertEqual(state.read_tree(first), guest)

    def test_reset_and_invalid_image_keep_previous_generation(self):
        fresh = self.image("fresh.afs", {"hello": b"world"})
        first, _ = state.prepare(self.state, fresh)
        first.write_bytes(b"invalid")
        with self.assertRaises((ValueError, OSError)):
            state.prepare(self.state, fresh)
        self.assertEqual(state.current_generation(self.state), first.parent)
        reset, _ = state.prepare(self.state, fresh, reset=True)
        self.assertNotEqual(reset, first)
        self.assertEqual(first.read_bytes(), b"invalid")
        self.assertEqual(state.read_tree(reset), {"hello": b"world"})

    def test_directory_removal_and_replacement(self):
        old = {"folder": None, "folder/a": b"a", "file": b"x"}
        guest = {"file": None, "file/child": b"y"}
        fresh = dict(old, **{"folder/new": b"new"})
        result, _ = state.merge_trees(old, guest, fresh)
        self.assertEqual(result, guest)


if __name__ == "__main__":
    unittest.main()
