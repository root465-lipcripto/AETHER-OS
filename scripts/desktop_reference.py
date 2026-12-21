"""Read the checked-in AWP2 wallpaper for framebuffer test expectations."""
from pathlib import Path

ROOT = Path(__file__).resolve().parents[1]
DATA = (ROOT / "assets/desktop/iceberg.awp").read_bytes()


def wallpaper_pixel(x, y):
    if not (0 <= x < 640 and 0 <= y < 400) or DATA[:4] != b"AWP2":
        raise ValueError("invalid wallpaper or coordinates")
    index = DATA[772 + y * 640 + x]
    return tuple(DATA[4 + index * 3:7 + index * 3])
