"""Read optional PNG/GIF desktop artwork for the build-time icon compiler."""

MAX_FRAMES = 32
MAX_FRAME_TICKS = 1000


def read_image(path, width, height):
    try:
        from PIL import Image
    except ImportError as error:
        raise ValueError("PNG/GIF icon compilation requires Pillow") from error

    frames = []
    with Image.open(path) as image:
        if image.format not in ("PNG", "GIF") or image.size != (width, height):
            raise ValueError(f"{path}: expected a {width}x{height} PNG or GIF")
        count = getattr(image, "n_frames", 1)
        if not 1 <= count <= MAX_FRAMES:
            raise ValueError(f"{path}: expected 1 to {MAX_FRAMES} frames")
        for index in range(count):
            image.seek(index)
            duration = image.info.get("duration", 250)
            if not isinstance(duration, (int, float)) or not 0 < duration <= MAX_FRAME_TICKS * 10:
                raise ValueError(f"{path}: invalid duration for frame {index}")
            ticks = max(1, int(duration / 10 + 0.5))
            rgba = image.convert("RGBA")
            data = rgba.get_flattened_data() if hasattr(rgba, "get_flattened_data") else rgba.getdata()
            pixels = tuple((a << 24) | (r << 16) | (g << 8) | b
                           if a else 0 for r, g, b, a in data)
            frames.append((ticks, pixels))
    return frames
