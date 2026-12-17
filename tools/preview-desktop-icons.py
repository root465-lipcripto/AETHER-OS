#!/usr/bin/env python3
"""Preview the compositor's icon pixels. Requires a C compiler and Pillow."""
from pathlib import Path
import runpy
import subprocess
import tempfile

from PIL import Image
from desktop_icon_images import read_image

ROOT = Path(__file__).resolve().parents[1]
art = runpy.run_path(str(ROOT / "tools/build-desktop-icons.py"))


def durations(name):
    directory = ROOT / "assets/desktop"
    for extension in (".png", ".gif"):
        path = directory / (name + extension)
        if path.exists():
            return [ticks * 10 for ticks, _ in read_image(path, art["WIDTH"], art["HEIGHT"])]
    return [250] * art["FRAMES"]


def main():
    subprocess.run(["python3", ROOT / "tools/build-desktop-icons.py", "--check"], check=True)
    with tempfile.TemporaryDirectory() as temporary:
        renderer = Path(temporary) / "render-icons"
        subprocess.run(["cc", "-std=c11", "-Wall", "-Wextra", "-Werror",
                        "-I", ROOT / "userspace/include", ROOT / "tools/render-desktop-icons.c",
                        "-o", renderer], check=True)

        def render(icon=-1, phase=0):
            pixels = subprocess.check_output([renderer, str(icon), str(phase)])
            return Image.frombytes("RGB", (64, 170), pixels).resize((192, 510), Image.Resampling.NEAREST)

        resting = render()
        frames, timing = [resting], [500]
        for icon, name in enumerate(art["NAMES"]):
            for phase, duration in enumerate(durations(name)):
                frames.append(render(icon, phase))
                timing.append(duration)
            frames.append(resting)
            timing.append(500)
        output = ROOT / "docs/assets"
        output.mkdir(parents=True, exist_ok=True)
        resting.save(output / "desktop-icons-rest.png")
        resting.save(output / "desktop-icons-hover.gif", save_all=True,
                     append_images=frames[1:], duration=timing, loop=0, disposal=2)


if __name__ == "__main__":
    main()
