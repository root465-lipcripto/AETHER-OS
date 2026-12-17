#!/usr/bin/env python3
"""Check CMOS decoding and Gregorian conversion against Python's calendar."""
import ctypes as c
from datetime import datetime, timedelta, timezone
from pathlib import Path
import random
import unittest

ROOT = Path(__file__).resolve().parents[1]
lib = c.CDLL(str(ROOT / "build/libaether-rtc-test.so"))


class Sample(c.Structure):
    _fields_ = [(name, c.c_uint8) for name in
                ("second", "minute", "hour", "day", "month", "year", "status_b")]


lib.aether_rtc_decode.argtypes = [c.POINTER(Sample), c.POINTER(c.c_uint64)]
lib.aether_rtc_decode.restype = c.c_bool
lib.aether_rtc_format.argtypes = [c.c_uint64]
lib.aether_rtc_format.restype = c.c_uint64
EPOCH = datetime(2000, 1, 1, tzinfo=timezone.utc)


def bcd(n):
    return n // 10 * 16 + n % 10


class RtcTests(unittest.TestCase):
    def test_roundtrips(self):
        rng = random.Random(41)
        for _ in range(1000):
            date = EPOCH + timedelta(seconds=rng.randrange(36525 * 86400))
            expected = int((date-EPOCH).total_seconds())
            for binary, full in ((False, False), (False, True), (True, False), (True, True)):
                encode = (lambda n: n) if binary else bcd
                hour = date.hour if full else (date.hour % 12 or 12)
                hour = encode(hour) | (0x80 if not full and date.hour >= 12 else 0)
                sample = Sample(encode(date.second), encode(date.minute), hour, encode(date.day),
                                encode(date.month), encode(date.year-2000),
                                (4 if binary else 0) | (2 if full else 0))
                seconds = c.c_uint64()
                self.assertTrue(lib.aether_rtc_decode(c.byref(sample), c.byref(seconds)))
                self.assertEqual(seconds.value, expected)
                self.assertEqual(lib.aether_rtc_format(seconds), int(date.strftime("%Y%m%d%H%M%S")))

    def test_invalid(self):
        for sample in (Sample(0, 0, 0, 1, 1, 0, 0), Sample(0x6a, 0, 1, 1, 1, 0, 2),
                       Sample(0, 0, 0, 30, 2, 24, 6), Sample(0, 0, 0x80, 1, 1, 0, 6),
                       Sample(0, 0, 1, 1, 1, 0, 0x82)):
            self.assertFalse(lib.aether_rtc_decode(c.byref(sample), c.byref(c.c_uint64())))
        self.assertEqual(lib.aether_rtc_format(2**64-1), 0)


if __name__ == "__main__":
    unittest.main()
