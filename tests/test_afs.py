#!/usr/bin/env python3
from __future__ import annotations

import json
from pathlib import Path
import subprocess
import sys
import tempfile
import unittest

ROOT = Path(__file__).resolve().parents[1]
TOOL = ROOT / "tools" / "afs.py"


class AFSToolTests(unittest.TestCase):
    def setUp(self) -> None:
        self.temp = tempfile.TemporaryDirectory(prefix="aether-afs-")
        self.directory = Path(self.temp.name)
        self.image = self.directory / "disk.raw"

    def tearDown(self) -> None:
        self.temp.cleanup()

    def run_tool(self, *args: str, expected: int = 0) -> subprocess.CompletedProcess[str]:
        result = subprocess.run([sys.executable, str(TOOL), *args], text=True,
                                stdout=subprocess.PIPE, stderr=subprocess.PIPE)
        self.assertEqual(result.returncode, expected, result.stdout + result.stderr)
        return result

    def format(self) -> dict:
        if self.image.exists() or self.image.is_symlink():
            self.image.unlink()
        result = self.run_tool("format", str(self.image), "--size-mib", "1")
        return json.loads(result.stdout)

    def flip(self, byte_offset: int) -> None:
        data = bytearray(self.image.read_bytes())
        data[byte_offset] ^= 0x40
        self.image.write_bytes(data)

    def test_format_inspect_and_check(self) -> None:
        created = self.format()
        self.assertEqual(created["total_blocks"], 256)
        self.assertEqual(self.image.stat().st_size, 1024 * 1024)
        inspected = json.loads(self.run_tool("inspect", str(self.image)).stdout)
        self.assertEqual(inspected["format"], "AFS")
        self.assertEqual(inspected["version"], 1)
        self.assertEqual(inspected["root_inode"], 1)
        self.assertGreater(inspected["free_blocks"], 0)
        self.assertIn("AFS v1 image check passed", self.run_tool("check", str(self.image)).stdout)

    def test_formatter_never_overwrites_existing_path(self) -> None:
        self.image.write_bytes(b"preserve")
        self.run_tool("format", str(self.image), "--size-mib", "1", expected=1)
        self.assertEqual(self.image.read_bytes(), b"preserve")

    def test_formatter_rejects_misaligned_size_before_creating_file(self) -> None:
        sys.path.insert(0, str(ROOT))
        from tools.afs import AFSError, layout_for
        with self.assertRaises(AFSError):
            layout_for(1024 * 1024 + 512)
        self.assertFalse(self.image.exists())

    def test_multi_block_bitmap_image(self) -> None:
        result = self.run_tool("format", str(self.image), "--size-mib", "129")
        self.assertEqual(json.loads(result.stdout)["bitmap_blocks"], 2)
        inspected = json.loads(self.run_tool("inspect", str(self.image)).stdout)
        self.assertEqual(inspected["total_blocks"], (129 * 1024 * 1024) // 4096)
        self.assertGreater(inspected["free_blocks"], 0)

    def test_truncated_image_is_rejected(self) -> None:
        self.format()
        self.image.write_bytes(self.image.read_bytes()[:-1])
        result = self.run_tool("check", str(self.image), expected=1)
        self.assertIn("block aligned", result.stderr)

    def test_primary_and_backup_superblock_corruption_are_rejected(self) -> None:
        self.format()
        self.flip(64)
        result = self.run_tool("check", str(self.image), expected=1)
        self.assertIn("primary superblock: checksum mismatch", result.stderr)

        self.format()
        self.flip(self.image.stat().st_size - 4096 + 64)
        result = self.run_tool("check", str(self.image), expected=1)
        self.assertIn("backup superblock: checksum mismatch", result.stderr)

    def test_bitmap_corruption_is_rejected(self) -> None:
        self.format()
        self.flip(4096)
        result = self.run_tool("check", str(self.image), expected=1)
        self.assertIn("bitmap: checksum mismatch", result.stderr)

    def test_root_inode_and_directory_corruption_are_rejected(self) -> None:
        layout = self.format()
        self.flip(layout["inode_start"] * 4096 + 60)
        result = self.run_tool("check", str(self.image), expected=1)
        self.assertIn("root inode: checksum mismatch", result.stderr)

        layout = self.format()
        self.flip(layout["root_dir_block"] * 4096 + 100)
        result = self.run_tool("check", str(self.image), expected=1)
        self.assertIn("root directory: checksum mismatch", result.stderr)

    def test_symlink_target_is_not_overwritten(self) -> None:
        target = self.directory / "target"
        target.write_bytes(b"keep")
        self.image.symlink_to(target)
        self.run_tool("format", str(self.image), "--size-mib", "1", expected=1)
        self.assertEqual(target.read_bytes(), b"keep")


if __name__ == "__main__":
    unittest.main(verbosity=2)
