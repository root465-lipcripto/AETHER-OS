#!/usr/bin/env python3
"""Render an illustrative hover preview from the editable desktop icon frames.

Requires Pillow. This preview is generated from artwork, not a QEMU capture.
"""
from pathlib import Path
import runpy

from PIL import Image, ImageDraw
from desktop_icon_images import read_image

ROOT = Path(__file__).resolve().parents[1]
art = runpy.run_path(str(ROOT / "tools" / "build-desktop-icons.py"))
palette = art["PALETTE"]
names = art["NAMES"]
def load_frames(name):
    directory = ROOT / "assets" / "desktop"
    for extension in (".png", ".gif"):
        path = directory / (name + extension)
        if path.exists():
            return read_image(path, art["WIDTH"], art["HEIGHT"])
    text = (directory / (name + ".txt")).read_text().strip().split("\n\n")
    return [(25, tuple(palette[symbol] for row in frame.splitlines() for symbol in row))
            for frame in text]


frames = [load_frames(name) for name in names]


def render(active=-1, phase=0):
    image = Image.new("RGB", (174, 54), (12, 19, 31))
    draw = ImageDraw.Draw(image)
    for i, name in enumerate(names):
        left = 3 + i * 58
        if i == active:
            draw.rectangle((left, 2, left + 51, 49), outline=(100, 181, 255))
        pixels = frames[i][phase if i == active else 0][1]
        for y in range(art["HEIGHT"]):
            for x in range(art["WIDTH"]):
                color = pixels[y * art["WIDTH"] + x]
                if color >> 24:
                    alpha = color >> 24
                    rgb = ((color >> 16) & 255, (color >> 8) & 255, color & 255)
                    background = image.getpixel((left + 14 + x, 7 + y))
                    draw.point((left + 14 + x, 7 + y),
                               fill=tuple((c * alpha + b * (255 - alpha) + 127) // 255
                                          for c, b in zip(rgb, background)))
        label = name.upper()
        box = draw.textbbox((0, 0), label)
        draw.text((left + (52 - (box[2] - box[0])) // 2, 31), label, fill=(216, 227, 239))
    return image.resize((696, 216), Image.Resampling.NEAREST)


if __name__ == "__main__":
    output = ROOT / "docs" / "assets"
    output.mkdir(parents=True, exist_ok=True)
    render().save(output / "desktop-icons-rest.png")
    sequence = [render()]
    durations = [250]
    for icon in range(len(names)):
        for phase, (ticks, _) in enumerate(frames[icon]):
            sequence.append(render(icon, phase))
            durations.append(ticks * 10)
        sequence.append(render())
        durations.append(250)
    sequence[0].save(output / "desktop-icons-hover.gif", save_all=True,
                     append_images=sequence[1:], duration=durations, loop=0, disposal=2)
