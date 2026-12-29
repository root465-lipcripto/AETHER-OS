#!/usr/bin/env python3
from __future__ import annotations

import json
import os
import shutil
import socket
import subprocess
import sys
import time
import uuid
from pathlib import Path


ROOT = Path(__file__).resolve().parent.parent
BUILD = ROOT / "build"
QEMU = os.environ.get("AETHER_QEMU", "qemu-system-x86_64")
QEMU_CPU = os.environ.get("AETHER_QEMU_CPU", "qemu64")
OVMF_CODE = Path(os.environ.get("AETHER_OVMF_CODE", "/usr/share/edk2/ovmf/OVMF_CODE.fd"))
OVMF_VARS = Path(os.environ.get("AETHER_OVMF_VARS", "/usr/share/edk2/ovmf/OVMF_VARS.fd"))


def require(condition: bool, message: str) -> None:
    if not condition:
        raise RuntimeError(message)


def ppm_header(data: bytes) -> tuple[list[str], int]:
    index = 0
    tokens: list[str] = []
    for _ in range(4):
        while index < len(data):
            if data[index] in b" \t\r\n":
                index += 1
            elif data[index] == ord("#"):
                while index < len(data) and data[index] not in b"\r\n":
                    index += 1
            else:
                break
        start = index
        while index < len(data) and data[index] not in b" \t\r\n#":
            index += 1
        require(index > start, "truncated QEMU PPM header")
        tokens.append(data[start:index].decode("ascii"))
    require(data[index] in b" \t\r\n", "QEMU PPM has no pixel separator")
    index += 2 if data[index:index + 2] == b"\r\n" else 1
    return tokens, index


def build_afs(image: Path, suffix: str) -> None:
    init_object = BUILD / f"runtime-init-{suffix}.o"
    init_code = BUILD / f"runtime-init-{suffix}.bin"
    init_data = BUILD / f"runtime-init-{suffix}.data"
    init_aex = BUILD / f"runtime-init-{suffix}.aex"
    subprocess.run([sys.executable, str(ROOT / "tools/afs.py"), "format", str(image),
                    "--size-mib", "1"], check=True, stdout=subprocess.DEVNULL)
    subprocess.run(["as", "--64", "-o", str(init_object), str(ROOT / "examples/init.S")],
                   check=True)
    subprocess.run(["objcopy", "-O", "binary", "--only-section=.text", str(init_object),
                    str(init_code)], check=True)
    subprocess.run(["objcopy", "-O", "binary", "--only-section=.data", str(init_object),
                    str(init_data)], check=True)
    subprocess.run([sys.executable, str(ROOT / "tools/aex.py"), "pack", str(init_aex),
                    "--code", str(init_code), "--data", str(init_data),
                    "--bss-size", "0", "--stack-pages", "2"],
                   check=True, stdout=subprocess.DEVNULL)
    subprocess.run([sys.executable, str(ROOT / "tools/afs.py"), "put", str(image),
                    "init.aex", str(init_aex)], check=True, stdout=subprocess.DEVNULL)

    graphics_object = BUILD / f"runtime-graphics-{suffix}.o"
    graphics_code = BUILD / f"runtime-graphics-{suffix}.bin"
    graphics_data = BUILD / f"runtime-graphics-{suffix}.data"
    graphics_aex = BUILD / f"runtime-graphics-{suffix}.aex"
    subprocess.run(["as", "--64", "-o", str(graphics_object),
                    str(ROOT / "examples/graphics-surface-test.S")], check=True)
    subprocess.run(["objcopy", "-O", "binary", "--only-section=.text", str(graphics_object),
                    str(graphics_code)], check=True)
    subprocess.run(["objcopy", "-O", "binary", "--only-section=.data", str(graphics_object),
                    str(graphics_data)], check=True)
    subprocess.run([sys.executable, str(ROOT / "tools/aex.py"), "pack", str(graphics_aex),
                    "--code", str(graphics_code), "--data", str(graphics_data),
                    "--bss-size", "0", "--stack-pages", "2"],
                   check=True, stdout=subprocess.DEVNULL)
    subprocess.run([sys.executable, str(ROOT / "tools/afs.py"), "put", str(image),
                    "graphics.aex", str(graphics_aex)], check=True, stdout=subprocess.DEVNULL)

    overlay_object = BUILD / f"runtime-overlay-{suffix}.o"
    overlay_code = BUILD / f"runtime-overlay-{suffix}.bin"
    overlay_data = BUILD / f"runtime-overlay-{suffix}.data"
    overlay_aex = BUILD / f"runtime-overlay-{suffix}.aex"
    subprocess.run(["as", "--64", "-o", str(overlay_object),
                    str(ROOT / "examples/graphics-overlay-test.S")], check=True)
    subprocess.run(["objcopy", "-O", "binary", "--only-section=.text", str(overlay_object),
                    str(overlay_code)], check=True)
    subprocess.run(["objcopy", "-O", "binary", "--only-section=.data", str(overlay_object),
                    str(overlay_data)], check=True)
    subprocess.run([sys.executable, str(ROOT / "tools/aex.py"), "pack", str(overlay_aex),
                    "--code", str(overlay_code), "--data", str(overlay_data),
                    "--bss-size", "0", "--stack-pages", "2"],
                   check=True, stdout=subprocess.DEVNULL)
    subprocess.run([sys.executable, str(ROOT / "tools/afs.py"), "put", str(image),
                    "graphics-overlay.aex", str(overlay_aex)],
                   check=True, stdout=subprocess.DEVNULL)


def main() -> int:
    require(OVMF_CODE.is_file() and OVMF_VARS.is_file(), "OVMF firmware files not found")
    qemu = shutil.which(QEMU) if "/" not in QEMU else QEMU
    require(qemu is not None and Path(qemu).is_file(), "QEMU executable not found")
    bios_image = BUILD / "AETHER-UEFI.img"
    require(bios_image.is_file(), "build/AETHER-UEFI.img is missing; run make uefi-build")
    BUILD.mkdir(exist_ok=True)
    suffix = uuid.uuid4().hex
    image = BUILD / f"runtime-console-{suffix}.raw"
    vars_copy = BUILD / f"runtime-console-{suffix}.vars.fd"
    log = BUILD / f"runtime-console-{suffix}.serial.log"
    screenshot = BUILD / f"runtime-console-{suffix}.ppm"
    multi_surface_screenshot = BUILD / f"runtime-multisurface-{suffix}.ppm"
    restored_screenshot = BUILD / f"runtime-graphics-restored-{suffix}.ppm"
    scroll_screenshot = BUILD / f"runtime-console-scroll-{suffix}.ppm"
    serial_path = BUILD / f"rc-{suffix[:8]}.s"
    qmp_path = BUILD / f"rc-{suffix[:8]}.q"
    build_afs(image, suffix)
    shutil.copyfile(OVMF_VARS, vars_copy)
    qemu_command = [
        str(qemu), "-machine", "q35", "-cpu", QEMU_CPU, "-m", "256M",
        "-drive", f"if=pflash,unit=0,format=raw,readonly=on,file={OVMF_CODE}",
        "-drive", f"if=pflash,unit=1,format=raw,file={vars_copy}",
        "-drive", f"format=raw,file={bios_image},if=ide",
        "-drive", f"if=none,id=afs0,format=raw,file={image}",
        "-device", "virtio-blk-pci,drive=afs0,disable-modern=on",
        "-display", "none", "-chardev", f"socket,id=serial0,path={serial_path},server=on,wait=on",
        "-serial", "chardev:serial0", "-qmp", f"unix:{qmp_path},server=on,wait=off",
        "-monitor", "none", "-no-reboot", "-no-shutdown",
    ]
    process = None
    serial = qmp = None
    output = bytearray()
    try:
        with log.open("wb") as logfile:
            process = subprocess.Popen(qemu_command, stdout=logfile, stderr=subprocess.STDOUT)

            def connect(path: Path, timeout: float = 20.0) -> socket.socket:
                deadline = time.monotonic() + timeout
                while time.monotonic() < deadline:
                    if process is not None and process.poll() is not None:
                        raise RuntimeError(f"QEMU exited unexpectedly: {process.returncode}")
                    connection = socket.socket(socket.AF_UNIX, socket.SOCK_STREAM)
                    try:
                        connection.connect(str(path))
                        connection.settimeout(0.5)
                        return connection
                    except (FileNotFoundError, ConnectionRefusedError):
                        connection.close()
                        time.sleep(0.05)
                raise TimeoutError(f"timed out connecting to {path.name}")

            serial = connect(serial_path)
            qmp = connect(qmp_path)
            qmp_stream = qmp.makefile("rwb", buffering=0)

            def qmp_read() -> dict:
                while True:
                    line = qmp_stream.readline()
                    if not line:
                        raise RuntimeError("QMP closed before replying")
                    message = json.loads(line)
                    if "event" not in message:
                        return message

            require("QMP" in qmp_read(), "QMP greeting was not received")
            qmp_stream.write(b'{"execute":"qmp_capabilities"}\r\n')
            require("return" in qmp_read(), "QMP capabilities negotiation failed")

            def wait_serial(marker: bytes, timeout: float, occurrences: int = 1) -> None:
                deadline = time.monotonic() + timeout
                while output.count(marker) < occurrences:
                    if process.poll() is not None:
                        raise RuntimeError(f"QEMU exited before serial marker {marker!r}")
                    remaining = deadline - time.monotonic()
                    if remaining <= 0:
                        raise TimeoutError(f"timed out waiting for {marker!r}")
                    serial.settimeout(min(0.2, remaining))
                    try:
                        data = serial.recv(4096)
                    except TimeoutError:
                        continue
                    if not data:
                        raise RuntimeError("QEMU closed the serial connection")
                    output.extend(data)
                    logfile.write(data)
                    logfile.flush()

            def key(name: str) -> None:
                message = {"execute": "send-key", "arguments": {
                    "keys": [{"type": "qcode", "data": name}], "hold-time": 80}}
                qmp_stream.write(json.dumps(message).encode() + b"\r\n")
                require("return" in qmp_read(), f"QMP rejected key {name}")
                time.sleep(0.16)

            def pointer(events: list[dict]) -> None:
                message = {"execute": "input-send-event", "arguments": {"events": events}}
                qmp_stream.write(json.dumps(message).encode() + b"\r\n")
                require("return" in qmp_read(), "QMP rejected pointer input")
                time.sleep(0.16)

            def capture(path: Path) -> bytes:
                hmp = {"execute": "human-monitor-command", "arguments": {
                    "command-line": f"screendump {path}"}}
                qmp_stream.write(json.dumps(hmp).encode() + b"\r\n")
                require("return" in qmp_read(), "QMP screenshot command failed")
                deadline = time.monotonic() + 5.0
                while not path.is_file() and time.monotonic() < deadline:
                    time.sleep(0.05)
                require(path.is_file(), "QEMU did not save the framebuffer screenshot")
                return path.read_bytes()

            def bright_pixels(data: bytes, y_start: int, y_end: int,
                              width: int, height: int, pixel_offset: int) -> int:
                pixels = data[pixel_offset:]
                count = 0
                for y in range(max(0, y_start), min(height, y_end)):
                    start = (y * width + 32) * 3
                    end = (y * width + width - 32) * 3
                    for i in range(start, end, 3):
                        red, green, blue = pixels[i:i + 3]
                        if red > 190 and green > 200 and blue > 205:
                            count += 1
                return count

            def color_pixels(data: bytes, predicate, width: int, height: int,
                             pixel_offset: int) -> int:
                pixels = data[pixel_offset:]
                count = 0
                for y in range(100, height - 20):
                    start = (y * width + 32) * 3
                    end = (y * width + width - 32) * 3
                    for i in range(start, end, 3):
                        if predicate(*pixels[i:i + 3]):
                            count += 1
                return count

            def pixel(data: bytes, pixel_offset: int, x: int, y: int,
                      width: int, height: int) -> tuple[int, int, int]:
                require(0 <= x < width and 0 <= y < height, "pixel coordinate out of bounds")
                offset = pixel_offset + (y * width + x) * 3
                return tuple(data[offset:offset + 3])

            wait_serial(b"AETHER AFS user session started", 25.0)
            wait_serial(b"AETHER PS/2 mouse packet bytes=4", 3.0)
            for name in ("v", "e", "r", "s", "i", "o", "n", "ret"):
                key(name)
            wait_serial(b"AETHER ABI v1", 6.0)
            data = capture(screenshot)
            header, pixel_offset = ppm_header(data)
            require(header[0] == "P6", "QEMU screenshot is not RGB PPM")
            width, height, max_channel = map(int, header[1:])
            require(max_channel == 255 and width >= 500 and height >= 300,
                    "unexpected runtime screenshot dimensions")
            pixel_data = data[pixel_offset:]
            require(len(pixel_data) == width * height * 3, "runtime screenshot is truncated")
            require(bright_pixels(data, 100, height, width, height, pixel_offset) >= 100,
                    "no shell text was rendered in the runtime framebuffer area")

            serial.sendall(b"\x1b[31mred\x1b[0m\n")
            wait_serial(b"unknown command", 5.0)
            color_data = capture(BUILD / f"runtime-console-color-{suffix}.ppm")
            color_header, color_offset = ppm_header(color_data)
            color_width, color_height, color_maximum = map(int, color_header[1:])
            require(color_maximum == 255 and color_width == width and color_height == height,
                    "color screenshot mode differs from the initial screenshot")
            require(color_pixels(color_data, lambda r, g, b: r > 150 and g < 100 and b < 100,
                                 width, height, color_offset) >= 10,
                    "ANSI SGR foreground color was not rendered")

            serial.sendall(b"start graphics.aex\n")
            wait_serial(b"AETHER GRAPHICS SURFACE PRESENTED", 8.0)
            serial.sendall(b"start graphics-overlay.aex\n")
            wait_serial(b"AETHER SECOND GRAPHICS SURFACE PRESENTED", 8.0)
            wait_serial(b"AETHER BACKGROUND INPUT DENIED", 5.0)
            wait_serial(b"AETHER OVERLAY MOUSE READY", 5.0)
            multi_data = capture(multi_surface_screenshot)
            multi_header, multi_offset = ppm_header(multi_data)
            multi_width, multi_height, multi_maximum = map(int, multi_header[1:])
            require(multi_maximum == 255 and multi_width == width and multi_height == height and
                    len(multi_data) == multi_offset + width * height * 3,
                    "graphics screenshot dimensions or pixel data are invalid")
            require(pixel(multi_data, multi_offset, 110, 130, width, height) ==
                    (255, 0, 0), "opaque red surface quadrant was not composed")
            require(pixel(multi_data, multi_offset, 150, 130, width, height) ==
                    (0, 255, 0), "opaque green surface quadrant was not composed")
            require(pixel(multi_data, multi_offset, 110, 150, width, height) ==
                    (6, 9, 143), "half-alpha surface pixel was not blended over the desktop")
            require(pixel(multi_data, multi_offset, 150, 150, width, height) ==
                    (12, 19, 31), "transparent surface pixel changed the desktop")
            require(pixel(multi_data, multi_offset, 305, 125, width, height) ==
                    (255, 255, 0), "foreground graphics surface was not composed")

            pointer([
                {"type": "rel", "data": {"axis": "x", "value": 8}},
                {"type": "rel", "data": {"axis": "y", "value": 0}},
            ])
            wait_serial(b"AETHER OVERLAY MOUSE MOVE RECEIVED", 5.0)
            pointer([{"type": "btn", "data": {"down": True, "button": "left"}}])
            wait_serial(b"AETHER OVERLAY MOUSE LEFT RECEIVED", 5.0)
            pointer([{"type": "btn", "data": {"down": False, "button": "left"}}])
            pointer([{"type": "btn", "data": {"down": True, "button": "wheel-up"}}])
            wait_serial(b"AETHER OVERLAY MOUSE WHEEL-UP RECEIVED", 5.0)

            key("z")
            serial.sendall(b"stop 2\n")
            wait_serial(b"child stopped", 8.0)
            restored_data = capture(restored_screenshot)
            restored_header, restored_offset = ppm_header(restored_data)
            restored_width, restored_height, restored_maximum = map(int, restored_header[1:])
            require(restored_maximum == 255 and restored_width == width and
                    restored_height == height and
                    pixel(restored_data, restored_offset, 305, 125, width, height) ==
                    (12, 19, 31), "stopping the foreground task did not remove its surface")
            require(pixel(restored_data, restored_offset, 110, 130, width, height) ==
                    (255, 0, 0), "background surface was not restored after foreground exit")

            key("x")
            wait_serial(b"AETHER GRAPHICS KEY x RECEIVED", 5.0)
            serial.sendall(b"stop 1\n")
            wait_serial(b"child stopped", 8.0, occurrences=2)

            help_count = 25
            serial.sendall(b"help\n" * help_count)
            expected_help_lines = help_count
            deadline = time.monotonic() + 10.0
            help_marker = b"help version ls [PATH] cat PATH mkdir PATH rename OLD NEW rm PATH run FILE [ARGS...] start FILE start-read FILE start-net FILE edit FILE settings browse terminal games stage-update status reap wait N stop N exit"
            while output.count(help_marker) < expected_help_lines and time.monotonic() < deadline:
                serial.settimeout(0.2)
                try:
                    chunk = serial.recv(4096)
                except TimeoutError:
                    continue
                if chunk:
                    output.extend(chunk)
                    logfile.write(chunk)
                    logfile.flush()
            require(output.count(help_marker) >= expected_help_lines,
                    "shell did not produce the repeated output needed to test scrolling")
            while output.lower().count(b"aether>") < expected_help_lines + 3 and \
                    time.monotonic() < deadline:
                serial.settimeout(0.2)
                try:
                    chunk = serial.recv(4096)
                except TimeoutError:
                    continue
                if chunk:
                    output.extend(chunk)
                    logfile.write(chunk)
                    logfile.flush()
            require(output.lower().count(b"aether>") >= expected_help_lines + 3,
                    "shell did not return to the prompt after the scrolling output")
            # Wait until the response and its following prompt have both
            # reached the framebuffer before checking the caret pixels.
            serial.sendall(b"version\n")
            wait_serial(b"AETHER ABI v1", 6.0, occurrences=2)
            wait_serial(b"aether> ", 6.0, occurrences=expected_help_lines + 4)
            scroll_data = capture(scroll_screenshot)
            scroll_header, scroll_offset = ppm_header(scroll_data)
            scroll_width, scroll_height, scroll_maximum = map(int, scroll_header[1:])
            require(scroll_maximum == 255 and scroll_width == width and scroll_height == height,
                    "scroll screenshot mode differs from the first screenshot")
            require(len(scroll_data) == scroll_offset + width * height * 3,
                    "scroll screenshot is truncated")
            require(bright_pixels(scroll_data, height - 80, height - 20,
                                  width, height, scroll_offset) >= 10,
                    "console output did not remain visible near the bottom after scrolling")
            require(color_pixels(scroll_data,
                                 lambda r, g, b: (r, g, b) == (47, 212, 194),
                                 width, height, scroll_offset) >= 5,
                    "text cursor was not rendered in the console area")
            serial.sendall(b"exit\n")
            wait_serial(b"AETHER AFS user session ended", 8.0)
            require(b"AETHER UART IRQ4 bytes=211" in output,
                    "UART byte count did not match the scroll and exit commands")
            require(b"AETHER PS2 IRQ1 keys=10" in output,
                    "PS/2 key count did not include both translated input events")
            mouse_marker = b"AETHER PS2 IRQ12 packets="
            require(mouse_marker in output, "PS/2 mouse packet count was not reported")
            packet_count = int(output.split(mouse_marker, 1)[1].splitlines()[0])
            require(packet_count >= 3, "QMP movement and button packets did not reach IRQ12")
    except Exception as error:
        print(f"UEFI runtime-console test failed: {error}", file=sys.stderr)
        if output:
            print(output.decode("latin-1", errors="replace"), file=sys.stderr)
        elif log.exists():
            print(log.read_text(errors="replace"), file=sys.stderr)
        return 1
    finally:
        if serial is not None:
            serial.close()
        if qmp is not None:
            qmp.close()
        if process is not None and process.poll() is None:
            process.terminate()
            try:
                process.wait(timeout=3)
            except subprocess.TimeoutExpired:
                process.kill()
                process.wait()
        for path in (serial_path, qmp_path):
            try:
                path.unlink()
            except FileNotFoundError:
                pass
    print(f"UEFI runtime framebuffer console passed; screenshot: {screenshot}")
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
