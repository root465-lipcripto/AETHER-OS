#!/usr/bin/env python3
from __future__ import annotations

import json
from pathlib import Path
import subprocess
import struct
import sys
import tempfile
import unittest
import zlib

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
        self.assertEqual(inspected["journal_blocks"], 40)
        self.assertEqual(inspected["journal_state"], 0)
        self.assertEqual(inspected["journal_sequence"], 0)
        self.assertGreater(inspected["free_blocks"], 0)
        self.assertIn("AFS v1 image check passed", self.run_tool("check", str(self.image)).stdout)

    def test_journal_uses_second_valid_header_copy(self) -> None:
        self.format()
        sys.path.insert(0, str(ROOT))
        from tools.afs import BLOCK_SIZE
        journal = int.from_bytes(self.image.read_bytes()[112:120], "little")
        self.flip((journal + 1) * BLOCK_SIZE + 500)
        inspected = json.loads(self.run_tool("inspect", str(self.image)).stdout)
        self.assertEqual(inspected["journal_state"], 0)

    def test_journal_rejects_when_both_header_copies_are_invalid(self) -> None:
        self.format()
        sys.path.insert(0, str(ROOT))
        from tools.afs import BLOCK_SIZE
        journal = int.from_bytes(self.image.read_bytes()[112:120], "little")
        self.flip(journal * BLOCK_SIZE + 500)
        self.flip((journal + 1) * BLOCK_SIZE + 500)
        result = self.run_tool("check", str(self.image), expected=1)
        self.assertIn("journal header: both copies are invalid", result.stderr)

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

    def test_put_file_updates_inode_directory_and_extent(self) -> None:
        layout = self.format()
        source = self.directory / "payload.bin"
        payload = bytes((index * 17 + 3) & 0xff for index in range(9000))
        source.write_bytes(payload)
        result = json.loads(self.run_tool("put", str(self.image), "payload.bin",
                                          str(source)).stdout)
        self.assertEqual(result["size"], len(payload))
        inspected = json.loads(self.run_tool("inspect", str(self.image)).stdout)
        self.assertEqual(inspected["file_count"], 1)
        self.assertEqual(inspected["used_blocks"], 49)
        data = self.image.read_bytes()
        inode_offset = layout["inode_start"] * 4096 + (result["inode"] - 1) * 128
        inode = data[inode_offset:inode_offset + 128]
        extent_start = int.from_bytes(inode[48:56], "little")
        extent_blocks = int.from_bytes(inode[56:64], "little")
        self.assertEqual(extent_blocks, 3)
        start = extent_start * 4096
        self.assertEqual(data[start:start + len(payload)], payload)
        self.assertEqual(data[start + len(payload):start + extent_blocks * 4096],
                         bytes(extent_blocks * 4096 - len(payload)))

    def test_empty_file_and_zero_length_reads_are_represented(self) -> None:
        self.format()
        source = self.directory / "empty"
        source.write_bytes(b"")
        self.run_tool("put", str(self.image), "empty", str(source))
        inspected = json.loads(self.run_tool("inspect", str(self.image)).stdout)
        self.assertEqual(inspected["file_count"], 1)
        self.assertEqual(inspected["used_blocks"], 46)

    def test_put_allocates_non_overlapping_extents_for_multiple_files(self) -> None:
        self.format()
        first = self.directory / "first.bin"
        second = self.directory / "second.bin"
        first.write_bytes(b"A" * 5000)
        second.write_bytes(b"B" * 1000)
        self.run_tool("put", str(self.image), "first.bin", str(first))
        self.run_tool("put", str(self.image), "second.bin", str(second))
        inspected = json.loads(self.run_tool("inspect", str(self.image)).stdout)
        self.assertEqual(inspected["file_count"], 2)
        self.assertEqual(inspected["used_blocks"], 49)

    def test_put_refuses_duplicate_names_and_unsafe_targets(self) -> None:
        self.format()
        source = self.directory / "note.txt"
        source.write_text("abc")
        self.run_tool("put", str(self.image), "note.txt", str(source))
        before = self.image.read_bytes()
        self.run_tool("put", str(self.image), "note.txt", str(source), expected=1)
        self.assertEqual(self.image.read_bytes(), before)
        self.run_tool("put", str(self.image), "../escape", str(source), expected=1)
        link = self.directory / "image-link.afs"
        link.symlink_to(self.image)
        self.run_tool("put", str(link), "other.txt", str(source), expected=1)
        self.assertEqual(self.image.read_bytes(), before)

    def test_nested_directories_and_validation(self) -> None:
        layout = self.format()
        source = self.directory / "data"
        source.write_bytes(b"nested data" * 500)
        self.run_tool("mkdir", str(self.image), "docs")
        nested = json.loads(self.run_tool("mkdir", str(self.image), "docs/nested").stdout)
        self.run_tool("put", str(self.image), "/docs/nested/note.txt", str(source))
        self.run_tool("put", str(self.image), "root.txt", str(source))
        report = json.loads(self.run_tool("inspect", str(self.image)).stdout)
        self.assertEqual((report["directory_count"], report["file_count"], report["features"]), (2, 2, 3))
        before = self.image.read_bytes()
        for name in ("docs", "docs/nested", "docs/../bad", "docs//bad", "docs/bad\nname",
                     "docs/bad\tname", "missing/file",
                     "root.txt/file", "docs/nested/note.txt", "/"):
            self.run_tool("mkdir", str(self.image), name, expected=1)
            self.assertEqual(self.image.read_bytes(), before)
        inode_at = layout["inode_start"] * 4096 + (nested["inode"] - 1) * 128
        block = struct.unpack_from("<Q", before, inode_at + 48)[0]
        damaged = bytearray(before)
        start = block * 4096
        struct.pack_into("<I", damaged, start + 128, 1)  # Wrong parent, valid checksum.
        struct.pack_into("<I", damaged, start + 60, 0)
        struct.pack_into("<I", damaged, start + 60, zlib.crc32(damaged[start:start + 4096]) & 0xffffffff)
        self.image.write_bytes(damaged)
        self.assertIn("invalid dot entries", self.run_tool("check", str(self.image), expected=1).stderr)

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
