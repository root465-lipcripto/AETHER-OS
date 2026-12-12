#!/usr/bin/env python3
from __future__ import annotations

import importlib.util
from pathlib import Path
import struct
import tempfile
import unittest
import zlib

MODULE_PATH = Path(__file__).resolve().parents[1] / "tools" / "aex.py"
SPEC = importlib.util.spec_from_file_location("aex", MODULE_PATH)
assert SPEC and SPEC.loader
aex = importlib.util.module_from_spec(SPEC)
SPEC.loader.exec_module(aex)


class AEXTests(unittest.TestCase):
    def setUp(self) -> None:
        self.temporary = tempfile.TemporaryDirectory()
        self.directory = Path(self.temporary.name)
        self.output = self.directory / "program.aex"

    def tearDown(self) -> None:
        self.temporary.cleanup()

    def image(self, code: bytes = b"\x90\xc3", data: bytes = b"abc",
              bss_size: int = 17, stack_pages: int = 2) -> bytes:
        aex.pack_image(self.output, code, data, 0, bss_size, stack_pages)
        return self.output.read_bytes()

    def test_pack_and_check_sections(self) -> None:
        report = aex.validate(self.image())
        self.assertEqual(report["code_size"], 2)
        self.assertEqual(report["data_size"], 3)
        self.assertEqual(report["bss_size"], 17)
        self.assertEqual(report["stack_pages"], 2)

    def test_checksum_and_truncation_are_rejected(self) -> None:
        valid = self.image()
        damaged = bytearray(valid)
        damaged[-1] ^= 1
        with self.assertRaises(aex.AEXError):
            aex.validate(bytes(damaged))
        with self.assertRaises(aex.AEXError):
            aex.validate(valid[:-1])

    def test_reserved_fields_and_padding_are_checked(self) -> None:
        valid = self.image(code=b"\x90", data=b"x")
        bad_reserved = bytearray(valid)
        bad_reserved[63] = 1
        self.reseal(bad_reserved)
        with self.assertRaises(aex.AEXError):
            aex.validate(bytes(bad_reserved))
        bad_padding = bytearray(valid)
        bad_padding[65] = 0x7f
        self.reseal(bad_padding)
        with self.assertRaises(aex.AEXError):
            aex.validate(bytes(bad_padding))

    def test_entry_section_and_stack_bounds_are_checked(self) -> None:
        with self.assertRaises(aex.AEXError):
            aex.pack_image(self.output, b"x", b"", 1, 0, 1)
        with self.assertRaises(aex.AEXError):
            aex.pack_image(self.output, b"x", b"", 0, 0, 9)
        valid = bytearray(self.image())
        struct.pack_into("<I", valid, 12, 999)
        self.reseal(valid)
        with self.assertRaises(aex.AEXError):
            aex.validate(bytes(valid))

    def test_data_bss_limit_boundary(self) -> None:
        report = aex.pack_image(self.output, b"\xc3", b"", 0,
                                aex.MAX_DATA_BSS, 1)
        self.assertEqual(report["bss_size"], aex.MAX_DATA_BSS)
        self.output.unlink()
        with self.assertRaises(aex.AEXError):
            aex.pack_image(self.output, b"\xc3", b"", 0,
                            aex.MAX_DATA_BSS + 1, 1)

    @staticmethod
    def reseal(image: bytearray) -> None:
        struct.pack_into("<I", image, aex.CHECKSUM_OFFSET, 0)
        struct.pack_into("<I", image, aex.CHECKSUM_OFFSET,
                         zlib.crc32(image) & 0xFFFFFFFF)


if __name__ == "__main__":
    unittest.main(verbosity=2)
