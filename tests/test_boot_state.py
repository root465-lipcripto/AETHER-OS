#!/usr/bin/env python3
"""Check boot record interoperability and transitions against the native code."""
import ctypes as c
from pathlib import Path
import sys
import struct
import unittest

ROOT = Path(__file__).resolve().parents[1]
sys.path.insert(0, str(ROOT / "tools"))
import boot_slots as slots

lib = c.CDLL(str(ROOT / "build/libaether-boot-state.so"))
Byte = c.c_uint8
Record = Byte * 72


class State(c.Structure):
    _fields_ = [("generation", c.c_uint64), ("confirmed_sequence", c.c_uint64),
                ("trial_sequence", c.c_uint64), ("confirmed_slot", Byte),
                ("trial_slot", Byte), ("attempts", Byte)]


for name, args, result in (
    ("encode", [c.POINTER(State), c.c_void_p], c.c_bool),
    ("decode", [c.c_void_p, c.POINTER(State)], c.c_bool),
    ("select", [c.c_void_p, c.c_void_p, c.POINTER(State)], c.c_int),
    ("stage", [c.POINTER(State), Byte, c.c_uint64], c.c_bool),
    ("attempt", [c.POINTER(State)], c.c_bool),
    ("abandon", [c.POINTER(State)], c.c_bool),
    ("confirm", [c.POINTER(State), c.c_uint64], c.c_bool),
):
    fn = getattr(lib, "aether_boot_state_" + name)
    fn.argtypes, fn.restype = args, result


def encode(state):
    data = Record()
    assert lib.aether_boot_state_encode(c.byref(state), data)
    return bytes(data)


class BootStateTests(unittest.TestCase):
    def test_interoperable_transitions(self):
        native = State(1, 41, 0, 0, 255, 0)
        initial = slots.State(1, 41, 0, 0, 255, 0)
        self.assertEqual(encode(native), initial.encode())
        self.assertFalse(lib.aether_boot_state_confirm(c.byref(native), 42))
        self.assertTrue(lib.aether_boot_state_stage(c.byref(native), 1, 42))
        self.assertFalse(lib.aether_boot_state_stage(c.byref(native), 1, 43))
        self.assertFalse(lib.aether_boot_state_confirm(c.byref(native), 42))
        self.assertEqual(slots.State.decode(encode(native)),
                         slots.State(2, 41, 42, 0, 1, 3))
        for attempts in (2, 1, 0):
            self.assertTrue(lib.aether_boot_state_attempt(c.byref(native)))
            self.assertEqual(slots.State.decode(encode(native)).attempts, attempts)
        self.assertFalse(lib.aether_boot_state_attempt(c.byref(native)))
        self.assertFalse(lib.aether_boot_state_confirm(c.byref(native), 41))
        self.assertTrue(lib.aether_boot_state_confirm(c.byref(native), 42))
        self.assertEqual(slots.State.decode(encode(native)), slots.State(6, 42, 0, 1, 255, 0))
        self.assertTrue(lib.aether_boot_state_stage(c.byref(native), 0, 43))
        self.assertTrue(lib.aether_boot_state_abandon(c.byref(native)))
        self.assertEqual(slots.State.decode(encode(native)).confirmed_sequence, 42)

    def test_torn_records_and_conflicts(self):
        a = slots.State(1, 41, 0, 0, 255, 0).encode()
        b = slots.State(2, 41, 42, 0, 1, 3).encode()
        for offset in range(72):
            broken = bytearray(b)
            broken[offset] ^= 1
            out = State()
            self.assertEqual(lib.aether_boot_state_select(a, bytes(broken), c.byref(out)), 0)
            self.assertEqual(out.generation, 1)
            with self.assertRaises(ValueError):
                slots.State.decode(bytes(broken))
        for length in range(72):
            with self.assertRaises(ValueError):
                slots.State.decode(b[:length])
        conflicting = slots.State(1, 42, 0, 1, 255, 0).encode()
        out = State()
        self.assertEqual(lib.aether_boot_state_select(a, conflicting, c.byref(out)), -1)
        with self.assertRaises(ValueError):
            slots.select([a, conflicting])
        self.assertEqual(lib.aether_boot_state_select(bytes(72), bytes(72), c.byref(out)), -1)

    def test_invalid_and_overflow(self):
        native = State((1 << 64) - 1, 41, 0, 0, 255, 0)
        self.assertFalse(lib.aether_boot_state_stage(c.byref(native), 1, 42))
        self.assertEqual(native.generation, (1 << 64) - 1)
        native = State(1, 41, 0, 0, 255, 0)
        for slot, sequence in ((0, 42), (2, 42), (1, 41), (1, 40)):
            self.assertFalse(lib.aether_boot_state_stage(c.byref(native), slot, sequence))
        self.assertEqual(encode(native), slots.State(1, 41, 0, 0, 255, 0).encode())

    def test_kernel_preflight(self):
        payload = bytearray(4096 + slots.KERNEL_HEADER.size)
        slots.KERNEL_HEADER.pack_into(payload, 4096, slots.KERNEL_MAGIC, 1, 56, 1, 0,
                                      len(payload), 8192, 0, 0, 0)
        checksum = 0x811c9dc5
        for byte in payload:
            checksum = ((checksum ^ byte) * 0x01000193) & 0xffffffff
        struct.pack_into("<I", payload, 4096 + 48, checksum)
        slots.validate_kernel(payload)
        for offset in (0, 4096 + 8, 4096 + 32, 4096 + 48):
            broken = payload.copy()
            broken[offset] ^= 1
            with self.assertRaises(ValueError):
                slots.validate_kernel(broken)
        with self.assertRaises(ValueError):
            slots.validate_kernel(b"invalid")


if __name__ == "__main__":
    unittest.main()
