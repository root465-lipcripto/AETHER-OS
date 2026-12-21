#!/usr/bin/env python3
"""Validate the checked-in wallpaper and its indexed pixel layout."""
from pathlib import Path
import struct
import subprocess
import tempfile
import unittest

ROOT = Path(__file__).resolve().parents[1]


class WallpaperTests(unittest.TestCase):
    def test_format_and_source(self):
        data = (ROOT / "assets/desktop/iceberg.awp").read_bytes()
        self.assertEqual(data[:4], b"AWP2")
        self.assertEqual(len(data), 4 + 256 * 3 + 640 * 400)
        png = (ROOT / "assets/desktop/iceberg.png").read_bytes()
        self.assertEqual(png[:8], b"\x89PNG\r\n\x1a\n")
        self.assertEqual(struct.unpack(">II", png[16:24]), (640, 400))
        self.assertGreater(len(set(data[772:])), 200)

    def test_native_lookup_matches_asset(self):
        with tempfile.TemporaryDirectory() as temporary:
            directory = Path(temporary)
            source = directory / "lookup.c"
            source.write_text('''
#include "desktop_wallpaper.h"
#include <stdio.h>
int main(void) {
    for (unsigned y = 0; y < 400; ++y)
        for (unsigned x = 0; x < 640; ++x) {
            uint32_t pixel = aether_wallpaper_pixel(x, y);
            putchar((pixel >> 16) & 255);
            putchar((pixel >> 8) & 255);
            putchar(pixel & 255);
        }
    return aether_wallpaper_pixel(640, 0) != 0;
}
''')
            binary = directory / "lookup"
            subprocess.run(["cc", "-std=c11", "-Wall", "-Wextra", "-Werror",
                            "-I", ROOT / "userspace/include", "-Wa,-I," + str(ROOT),
                            source, "-o", binary], check=True)
            actual = subprocess.check_output([binary])
        data = (ROOT / "assets/desktop/iceberg.awp").read_bytes()
        palette, indices = data[4:772], data[772:]
        expected = b"".join(palette[i * 3:i * 3 + 3] for i in indices)
        self.assertEqual(actual, expected)


if __name__ == "__main__":
    unittest.main()
