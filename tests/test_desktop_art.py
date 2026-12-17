#!/usr/bin/env python3
"""Exercise optional image imports and the generated C atlas."""
import importlib.util
from pathlib import Path
import shutil
import subprocess
import sys
import tempfile
import unittest

ROOT = Path(__file__).resolve().parents[1]
sys.path.insert(0, str(ROOT / "tools"))
spec = importlib.util.spec_from_file_location("icon_compiler", ROOT / "tools/build-desktop-icons.py")
compiler = importlib.util.module_from_spec(spec)
spec.loader.exec_module(compiler)

try:
    from PIL import Image
except ImportError:
    Image = None


@unittest.skipIf(Image is None, "Pillow is required for PNG/GIF import tests")
class DesktopArtTests(unittest.TestCase):
    def setUp(self):
        self.temp = tempfile.TemporaryDirectory()
        self.addCleanup(self.temp.cleanup)
        self.root = Path(self.temp.name)
        self.assets = self.root / "assets/desktop"
        self.assets.mkdir(parents=True)
        for name in compiler.NAMES:
            shutil.copy(ROOT / "assets/desktop" / (name + ".txt"), self.assets)

    def test_rgba_and_animation_in_generated_c(self):
        image = Image.new("RGBA", (24, 20))
        image.putpixel((0, 0), (12, 34, 56, 128))
        image.save(self.assets / "files.png")
        first = Image.new("RGB", (24, 20), (255, 0, 0))
        second = Image.new("RGB", (24, 20), (0, 255, 0))
        first.save(self.assets / "settings.gif", save_all=True, append_images=[second],
                   duration=[100, 300], loop=0)
        (self.root / "atlas.h").write_text(compiler.compile_atlas(self.root))
        (self.root / "check.c").write_text("""
#include "atlas.h"
#include <assert.h>
int main(void) {
    assert(aether_icon_art_custom(0) && aether_icon_art_custom(1));
    assert(!aether_icon_art_custom(2));
    assert(aether_icon_custom_pixel(0, 0, 0, 0) == 0x800c2238u);
    assert(aether_icon_custom_pixel(0, 1, 0, 0) == 0);
    assert(aether_icon_custom_pixel(1, 0, 0, 0) == 0xffff0000u);
    assert(aether_icon_custom_pixel(1, 0, 0, 1) == 0xff00ff00u);
    assert(aether_icon_frame_at(1, 9) == 0);
    assert(aether_icon_frame_at(1, 10) == 1);
    assert(aether_icon_frame_at(1, 39) == 1);
    assert(aether_icon_frame_at(1, 40) == 0);
    assert(aether_icon_frame_at(0, 10000) == 0);
    assert(aether_icon_frame_at(2, 25) == 1);
}
""")
        subprocess.run(["cc", "-std=c11", "-Wall", "-Wextra", "-Werror",
                        str(self.root / "check.c"), "-o", str(self.root / "check")], check=True)
        subprocess.run([self.root / "check"], check=True)

    def test_invalid_and_duplicate_images_are_rejected(self):
        Image.new("RGBA", (25, 20)).save(self.assets / "files.png")
        with self.assertRaises(ValueError):
            compiler.compile_atlas(self.root)
        Image.new("RGB", (24, 20)).save(self.assets / "files.gif")
        with self.assertRaises(ValueError):
            compiler.compile_atlas(self.root)


if __name__ == "__main__":
    unittest.main()
