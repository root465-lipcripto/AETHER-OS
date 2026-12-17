#!/usr/bin/env python3
"""Render an illustrative hover preview from the editable desktop icon frames.

Requires Pillow. This preview is generated from artwork, not a QEMU capture.
"""
from pathlib import Path
import runpy

from PIL import Image, ImageDraw

ROOT = Path(__file__).resolve().parents[1]
art = runpy.run_path(str(ROOT / "tools" / "build-desktop-icons.py"))
palette = art["PALETTE"]
names = art["NAMES"]
frames = [
    (ROOT / "assets" / "desktop" / (name + ".txt")).read_text().strip().split("\n\n")
    for name in names
]


def render(active=-1, phase=0):
    image = Image.new("RGB", (174, 54), (12, 19, 31))
    draw = ImageDraw.Draw(image)
    for i, name in enumerate(names):
        left = 3 + i * 58
        if i == active:
            draw.rectangle((left, 2, left + 51, 49), outline=(100, 181, 255))
        rows = frames[i][phase if i == active else 0].splitlines()
        for y, row in enumerate(rows):
            for x, symbol in enumerate(row):
                color = palette[symbol]
                if color >> 24:
                    draw.point((left + 14 + x, 7 + y),
                               fill=((color >> 16) & 255, (color >> 8) & 255, color & 255))
        label = name.upper()
        box = draw.textbbox((0, 0), label)
        draw.text((left + (52 - (box[2] - box[0])) // 2, 31), label, fill=(216, 227, 239))
    return image.resize((696, 216), Image.Resampling.NEAREST)


if __name__ == "__main__":
    output = ROOT / "docs" / "assets"
    output.mkdir(parents=True, exist_ok=True)
    render().save(output / "desktop-icons-rest.png")
    sequence = [render()]
    for icon in range(len(names)):
        sequence.extend(render(icon, phase) for phase in range(art["FRAMES"]))
        sequence.append(render())
    sequence[0].save(output / "desktop-icons-hover.gif", save_all=True,
                     append_images=sequence[1:], duration=250, loop=0, disposal=2)
