#!/usr/bin/env python3
"""Compile a 640x400 RGB PNG into AETHER's 256-color wallpaper."""
import argparse
from pathlib import Path

ROOT = Path(__file__).resolve().parents[1]
WIDTH, HEIGHT, COLORS = 640, 400, 256


def compile_wallpaper(image):
    from PIL import Image
    if image.size != (WIDTH, HEIGHT):
        raise ValueError("wallpaper source must be 640x400")
    indexed = image.convert("RGB").quantize(colors=COLORS, method=Image.Quantize.MEDIANCUT,
                                           dither=Image.Dither.NONE)
    palette = bytes(indexed.getpalette()[:COLORS * 3]).ljust(COLORS * 3, b"\0")
    return b"AWP2" + palette + indexed.tobytes()


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--check", action="store_true")
    args = parser.parse_args()
    from PIL import Image
    with Image.open(ROOT / "assets/desktop/iceberg.png") as image:
        data = compile_wallpaper(image)
    target = ROOT / "assets/desktop/iceberg.awp"
    if args.check:
        if target.read_bytes() != data:
            raise SystemExit("wallpaper is out of date")
    else:
        target.write_bytes(data)


if __name__ == "__main__":
    main()
