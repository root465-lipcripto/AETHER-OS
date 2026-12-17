#!/usr/bin/env python3
import ctypes as c
from pathlib import Path
import struct
import sys
import tempfile
import unittest
import zlib

ROOT = Path(__file__).resolve().parents[1]
sys.path.insert(0, str(ROOT / "tools"))
import afs
import gpt


class Volume(c.Structure):
    _fields_ = [("start", c.c_uint64), ("sectors", c.c_uint64), ("gpt", c.c_bool),
                ("disk_id", c.c_ubyte * 16), ("partition_id", c.c_ubyte * 16)]


Read = c.CFUNCTYPE(c.c_bool, c.c_void_p, c.c_uint64, c.c_void_p, c.c_size_t)
lib = c.CDLL(str(ROOT / "build/libaether-gpt-test.so"))
lib.aether_gpt_select.argtypes = [Read, c.c_void_p, c.c_uint64, c.c_uint32, c.c_void_p, c.c_void_p, c.POINTER(Volume)]
lib.aether_gpt_select.restype = c.c_bool
lib.aether_gpt_same.argtypes = [c.POINTER(Volume), c.POINTER(Volume)]
lib.aether_gpt_same.restype = c.c_bool
lib.aether_bios_disk_guid.argtypes = [c.c_void_p, c.c_void_p]
lib.aether_bios_disk_guid.restype = c.c_bool


def select(data, logical, boot_esp=None, boot_disk=None):
    @Read
    def read(_, sector, target, count):
        begin, end = sector * 512, (sector + count) * 512
        if end > len(data):
            return False
        c.memmove(target, bytes(data[begin:end]), end - begin)
        return True
    volume = Volume()
    ok = lib.aether_gpt_select(read, None, len(data) // 512, logical, boot_esp, boot_disk, c.byref(volume))
    return volume if ok else None


def reseal(data, logical):
    """Update both copies after deliberately changing a partition entry."""
    total = len(data) // logical
    blocks = 16384 // logical
    primary = bytes(data[2 * logical:2 * logical + 16384])
    data[(total - 1 - blocks) * logical:(total - 1) * logical] = primary
    for lba in (1, total - 1):
        offset = lba * logical
        struct.pack_into("<I", data, offset + 88, zlib.crc32(primary))
        struct.pack_into("<I", data, offset + 16, 0)
        struct.pack_into("<I", data, offset + 16, zlib.crc32(data[offset:offset + 92]))


class GPTTests(unittest.TestCase):
    def test_bios_handoff_record(self):
        guid = bytes(range(1, 17))
        body = b"AETHBIOS" + guid
        record = body + struct.pack("<I", zlib.crc32(body)) + bytes(4)
        result = c.create_string_buffer(16)
        self.assertTrue(lib.aether_bios_disk_guid(record, result))
        self.assertEqual(result.raw, guid)
        for index in range(len(record)):
            damaged = bytearray(record)
            damaged[index] ^= 1
            self.assertFalse(lib.aether_bios_disk_guid(bytes(damaged), result), index)
        body = b"AETHBIOS" + bytes(16)
        empty = body + struct.pack("<I", zlib.crc32(body)) + bytes(4)
        self.assertFalse(lib.aether_bios_disk_guid(empty, result))
        self.assertFalse(lib.aether_bios_disk_guid(None, result))
        self.assertFalse(lib.aether_bios_disk_guid(record, None))

    def test_layouts_and_corruption(self):
        with tempfile.TemporaryDirectory(dir=ROOT / "build") as tmp:
            root = Path(tmp)
            source, other = root / "afs", root / "other"
            afs.format_image(source, 2 * 1024 * 1024)
            other.write_bytes(b"untouched" * 1024)
            raw = select(source.read_bytes(), 512)
            self.assertFalse(raw.gpt)
            self.assertEqual(raw.sectors, 4096)
            self.assertIsNone(select(source.read_bytes(), 512, bytes(16)))
            for logical in (512, 4096):
                output = root / str(logical)
                gpt.create_image(source, output, logical, other)
                data = bytearray(output.read_bytes())
                volume = select(data, logical)
                self.assertIsNotNone(volume)
                self.assertTrue(volume.gpt)
                self.assertEqual((volume.start, volume.sectors), (2048, 4096))
                self.assertTrue(lib.aether_gpt_same(c.byref(volume), c.byref(select(data, logical))))
                for pos in (510, logical + 16, 2 * logical + 32, len(data) - logical + 16,
                            len(data) - 2 * logical + 3):
                    bad = data.copy()
                    bad[pos] ^= 1
                    self.assertIsNone(select(bad, logical), (logical, pos))
                for kind in ("overlap", "duplicate", "outside", "missing", "duplicate-id"):
                    bad = data.copy()
                    entry = 2 * logical
                    if kind == "overlap":
                        first = struct.unpack_from("<Q", bad, entry + 32)[0]
                        struct.pack_into("<Q", bad, entry + 128 + 32, first)
                    elif kind == "duplicate":
                        bad[entry + 128:entry + 144] = bad[entry:entry + 16]
                    elif kind == "outside":
                        struct.pack_into("<Q", bad, entry + 40, len(data))
                    elif kind == "missing":
                        bad[entry:entry + 16] = bytes(16)
                    else:
                        bad[entry + 144:entry + 160] = bad[entry + 16:entry + 32]
                    reseal(bad, logical)
                    self.assertIsNone(select(bad, logical), (logical, kind))
                changed = data.copy()
                changed[2 * logical + 16] ^= 1
                reseal(changed, logical)
                second = select(changed, logical)
                self.assertIsNotNone(second)
                self.assertFalse(lib.aether_gpt_same(c.byref(volume), c.byref(second)))

    def test_boot_esp_binding(self):
        with tempfile.TemporaryDirectory(dir=ROOT / "build") as tmp:
            root = Path(tmp)
            volume, esp, disk = root / "afs", root / "esp", root / "disk"
            afs.format_image(volume, 2 * 1024 * 1024)
            esp.write_bytes(bytes(1024 * 1024))
            gpt.create_partitioned_image(disk, 512, [(gpt.ESP_TYPE, "EFI", esp),
                                                    (gpt.AFS_TYPE, "AFS", volume)])
            data = disk.read_bytes()
            guid = data[2 * 512 + 16:2 * 512 + 32]
            self.assertIsNotNone(select(data, 512, guid))
            disk_guid = data[512 + 56:512 + 72]
            self.assertIsNotNone(select(data, 512, boot_disk=disk_guid))
            self.assertIsNone(select(data, 512, boot_disk=bytes(16)))
            self.assertIsNone(select(data, 512, bytes(16)))
            self.assertIsNone(select(data, 512, data[2 * 512 + 144:2 * 512 + 160]))


if __name__ == "__main__":
    unittest.main()
