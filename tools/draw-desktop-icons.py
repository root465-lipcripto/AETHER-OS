#!/usr/bin/env python3
"""Draw the small AETHER desktop illustrations as editable indexed frames."""
from pathlib import Path
import math
from PIL import Image, ImageDraw

ROOT = Path(__file__).resolve().parents[1]
SYMBOLS = ".KGHBLPSD W".replace(" ", "")
COLORS = [(0, 0, 0), (16, 25, 35), (211, 155, 57), (255, 216, 121),
          (130, 184, 217), (180, 221, 240), (220, 231, 239),
          (143, 163, 184), (72, 106, 135), (255, 255, 255)]
PALETTE = dict(zip(SYMBOLS, COLORS))


def draw_icon(name, frame):
    im = Image.new("RGB", (24, 20), (1, 2, 3))
    d = ImageDraw.Draw(im)
    c = PALETTE
    if name == "files":
        d.polygon([(2, 5), (3, 3), (9, 3), (12, 5), (20, 5), (22, 7),
                   (21, 16), (19, 18), (4, 18), (2, 16)], fill=c["K"])
        d.polygon([(3, 5), (4, 4), (9, 4), (12, 6), (20, 6), (21, 8),
                   (20, 15), (4, 15)], fill=c["G"])
        lift = (0, 1, 2, 1)[frame]
        d.polygon([(2, 9-lift), (21, 8-lift), (22, 10-lift), (20, 16),
                   (18, 17), (4, 17)], fill=c["K"])
        d.polygon([(3, 10-lift), (20, 9-lift), (21, 10-lift), (19, 15),
                   (18, 16), (5, 16)], fill=c["H"])
        d.line([(5, 15), (18, 15)], fill=c["G"])
    elif name == "settings":
        points = []
        for n in range(48):
            a = 2 * math.pi * (n / 48 + frame / 96)
            r = 8.5 if n % 6 in (0, 1, 2) else 6.8
            points.append((round(12 + r * math.cos(a)), round(9.5 + r * math.sin(a))))
        d.polygon(points, fill=c["K"])
        inner = [(round(12+(x-12)*.86), round(9.5+(y-9.5)*.86)) for x, y in points]
        d.polygon(inner, fill=c["B"])
        d.ellipse((8, 6, 16, 13), fill=c["K"])
        d.ellipse((10, 8, 14, 12), fill=c["L"])
        d.point((11, 8), fill=c["W"])
    elif name == "web":
        d.ellipse((3, 1, 21, 19), fill=c["K"])
        d.ellipse((4, 2, 20, 18), fill=c["D"])
        d.ellipse((5, 3, 19, 17), fill=c["B"])
        d.ellipse((8, 2, 16, 18), outline=c["L"])
        d.line([(5, 10), (19, 10)], fill=c["L"])
        d.arc((5, 4, 19, 10), 0, 180, fill=c["L"])
        d.arc((5, 10, 19, 16), 180, 360, fill=c["L"])
        glint = (7, 10, 14, 17)[frame]
        d.point((glint, 6), fill=c["W"])
    elif name == "games":
        d.rounded_rectangle((2, 5, 22, 16), radius=4, fill=c["K"])
        d.rounded_rectangle((3, 6, 21, 15), radius=3, fill=c["B"])
        d.polygon([(5, 13), (3, 18), (6, 18), (9, 14)], fill=c["D"])
        d.polygon([(15, 14), (18, 18), (21, 18), (19, 13)], fill=c["D"])
        d.line([(7, 8), (7, 13)], fill=c["K"], width=2)
        d.line([(5, 10), (10, 10)], fill=c["K"], width=2)
        d.ellipse((15, 8, 17, 10), fill=c["H"] if frame % 2 else c["D"])
        d.ellipse((18, 11, 20, 13), fill=c["H"] if frame % 2 == 0 else c["D"])
        if frame >= 2: d.point((12 + frame, 7), fill=c["W"])
    elif name == "terminal":
        d.rounded_rectangle((2, 3, 22, 17), radius=3, fill=c["K"])
        d.rounded_rectangle((3, 4, 21, 16), radius=2, fill=c["D"])
        d.rectangle((4, 7, 20, 15), fill=c["K"])
        d.line((5, 6, 19, 6), fill=c["B"])
        d.point((6, 5), fill=c["W"])
        d.line([(7, 9), (10, 11), (7, 13)], fill=c["L"], width=1)
        if frame != 2:
            d.line([(12, 13), (15 if frame == 1 else 16, 13)], fill=c["H"])
        if frame == 3:
            d.point((18, 10), fill=c["W"])
    else:
        d.polygon([(5, 2), (15, 2), (20, 7), (20, 17), (18, 19), (5, 19),
                   (3, 17), (3, 4)], fill=c["K"])
        d.polygon([(5, 3), (14, 3), (19, 8), (19, 17), (18, 18), (5, 18),
                   (4, 17), (4, 5)], fill=c["P"])
        d.polygon([(14, 3), (14, 8), (19, 8)], fill=c["B"])
        for row in range(3):
            y = 10 + row * 3
            d.line([(7, y), (15 if row != 2 else 12, y)],
                   fill=c["D"] if row == frame % 3 and frame else c["S"])
    return ["".join("." if im.getpixel((x, y)) == (1, 2, 3) else
                    next(k for k, v in PALETTE.items() if v == im.getpixel((x, y)))
                    for x in range(24)) for y in range(20)]


if __name__ == "__main__":
    for name in ("files", "settings", "editor", "web", "terminal", "games"):
        frames = ["\n".join(draw_icon(name, frame)) for frame in range(4)]
        (ROOT / f"assets/desktop/{name}.txt").write_text("\n\n".join(frames) + "\n", encoding="ascii")
