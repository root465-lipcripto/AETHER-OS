#!/usr/bin/env python3
import os
import re
import shutil
import socket
import subprocess
import time
from pathlib import Path


ROOT = Path(__file__).resolve().parent.parent
BUILD = ROOT / "build"
QEMU = os.environ.get("AETHER_QEMU", "qemu-system-x86_64")
QEMU_CPU = os.environ.get("AETHER_QEMU_CPU", "qemu64")
CODE = Path(os.environ.get("AETHER_OVMF_CODE", "/usr/share/edk2/ovmf/OVMF_CODE.fd"))
VARS = Path(os.environ.get("AETHER_OVMF_VARS", "/usr/share/edk2/ovmf/OVMF_VARS.fd"))


def require(condition, message):
    if not condition:
        raise SystemExit(f"UEFI framebuffer test failed: {message}")


def ppm_tokens(data):
    index = 0
    tokens = []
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
        require(index > start, "truncated PPM header")
        tokens.append(data[start:index].decode("ascii"))
    require(data[index] in b" \t\r\n", "PPM header has no pixel separator")
    if data[index:index + 2] == b"\r\n":
        index += 2
    else:
        index += 1
    return tokens, index


def main():
    require(CODE.is_file() and VARS.is_file(), "OVMF firmware files not found")
    qemu_path = shutil.which(QEMU) if "/" not in QEMU else QEMU
    require(qemu_path and Path(qemu_path).is_file(), "QEMU executable not found")
    BUILD.mkdir(exist_ok=True)
    variable_copy = BUILD / "OVMF_VARS.framebuffer-test.fd"
    serial_log = BUILD / "uefi-framebuffer-serial.log"
    screenshot = BUILD / "uefi-framebuffer-screen.ppm"
    monitor_path = BUILD / "uefi-framebuffer-monitor.sock"
    shutil.copyfile(VARS, variable_copy)
    for path in (serial_log, screenshot, monitor_path):
        try:
            path.unlink()
        except FileNotFoundError:
            pass

    process = subprocess.Popen(
        [
            qemu_path, "-machine", "q35", "-cpu", QEMU_CPU, "-m", "256M",
            "-drive", f"if=pflash,unit=0,format=raw,readonly=on,file={CODE}",
            "-drive", f"if=pflash,unit=1,format=raw,file={variable_copy}",
            "-drive", f"format=raw,file={BUILD / 'AETHER-UEFI.img'},if=ide",
            "-display", "none", "-serial", f"file:{serial_log}",
            "-monitor", f"unix:{monitor_path},server=on,wait=off",
            "-no-reboot", "-no-shutdown",
        ],
        stdout=subprocess.DEVNULL,
        stderr=subprocess.DEVNULL,
    )
    try:
        deadline = time.monotonic() + 20
        rendered_marker = b"AETHER GOP boot console rendered"
        while time.monotonic() < deadline and process.poll() is None:
            if serial_log.exists() and rendered_marker in serial_log.read_bytes():
                break
            time.sleep(0.1)
        else:
            log = serial_log.read_text(errors="replace") if serial_log.exists() else ""
            raise SystemExit(f"kernel did not render its GOP console:\n{log}")

        with socket.socket(socket.AF_UNIX, socket.SOCK_STREAM) as monitor:
            monitor.settimeout(5)
            monitor.connect(str(monitor_path))
            time.sleep(0.1)
            monitor.recv(4096)
            monitor.sendall(f"screendump {screenshot}\n".encode())
            deadline = time.monotonic() + 5
            while time.monotonic() < deadline and not screenshot.is_file():
                time.sleep(0.05)
        require(screenshot.is_file(), "QEMU did not produce a framebuffer screenshot")
    finally:
        process.terminate()
        try:
            process.wait(timeout=3)
        except subprocess.TimeoutExpired:
            process.kill()
            process.wait()

    data = screenshot.read_bytes()
    header, pixels_start = ppm_tokens(data)
    require(header[0] == "P6", "QEMU screenshot is not a binary RGB PPM")
    width, height, maximum = map(int, header[1:])
    require(maximum == 255 and width >= 500 and height >= 300,
            "unexpected GOP screenshot dimensions or channel depth")
    serial = serial_log.read_text(errors="replace")
    mode = re.search(
        r"^AETHER GOP framebuffer handoff: PASS (\d+)x(\d+) stride=(\d+) (?:RGBX8|BGRX8)$",
        serial,
        re.MULTILINE,
    )
    require(mode is not None, "validated GOP mode is missing from the serial log")
    require((width, height) == (int(mode.group(1)), int(mode.group(2))),
            "QEMU screenshot dimensions differ from the handed-off GOP mode")
    pixel_data = data[pixels_start:]
    require(len(pixel_data) == width * height * 3, "truncated QEMU screenshot")

    def pixel(x, y):
        offset = (y * width + x) * 3
        return tuple(pixel_data[offset:offset + 3])

    require(pixel(0, 2) == (47, 212, 194), "top status bar was not rendered")
    require(pixel(0, 20) == (12, 19, 31), "dark framebuffer background was not rendered")
    require(pixel(84, 64) == (47, 212, 194), "title glyph was not rendered")
    require(pixel(84, 100) == (225, 235, 241), "body text glyph was not rendered")
    require(pixel(32, 88) == (47, 212, 194), "console separator was not rendered")
    print(f"UEFI GOP screenshot pixel checks passed ({width}x{height})")


if __name__ == "__main__":
    main()
