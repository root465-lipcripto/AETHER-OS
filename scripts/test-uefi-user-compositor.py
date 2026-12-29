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
from desktop_reference import wallpaper_pixel
from pathlib import Path

ROOT = Path(__file__).resolve().parent.parent
BUILD = ROOT / "build"
QEMU = os.environ.get("AETHER_QEMU", "qemu-system-x86_64")
QEMU_CPU = os.environ.get("AETHER_QEMU_CPU", "qemu64")
QEMU_SMP = int(os.environ.get("AETHER_QEMU_SMP", "1"))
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


def pixel(data: bytes, offset: int, x: int, y: int, width: int,
          height: int) -> tuple[int, int, int]:
    # Convert logical desktop coordinates to the fullscreen framebuffer.
    require(0 <= x < 640 and 0 <= y < 400, "desktop coordinate out of bounds")
    x, y = (x * width + 639) // 640, (y * height + 399) // 400
    start = offset + (y * width + x) * 3
    return tuple(data[start:start + 3])


def verify_desktop_restart(command: list[str], serial_path: Path, qmp_path: Path,
                           screenshot: Path) -> None:
    process = subprocess.Popen(command, stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL)
    serial = qmp = None
    try:
        def connect(path: Path) -> socket.socket:
            deadline = time.monotonic() + 20
            while time.monotonic() < deadline and process.poll() is None:
                sock = socket.socket(socket.AF_UNIX, socket.SOCK_STREAM)
                try:
                    sock.connect(str(path))
                    sock.settimeout(20)
                    return sock
                except (FileNotFoundError, ConnectionRefusedError):
                    sock.close()
                    time.sleep(0.05)
            raise TimeoutError(f"restart socket unavailable: {path}")

        serial = connect(serial_path)
        qmp = connect(qmp_path)
        stream = qmp.makefile("rwb", buffering=0)
        def reply() -> dict:
            while True:
                line = stream.readline()
                if not line:
                    raise RuntimeError("restart QMP closed")
                message = json.loads(line)
                if "event" not in message:
                    return message
        require("QMP" in reply(), "restart QMP greeting missing")
        stream.write(b'{"execute":"qmp_capabilities"}\r\n')
        require("return" in reply(), "restart QMP negotiation failed")
        output = bytearray()
        deadline = time.monotonic() + 30
        while b"AETHER USER COMPOSITOR SERVICE READY" not in output:
            if time.monotonic() >= deadline:
                raise TimeoutError("compositor did not start after restart")
            data = serial.recv(4096)
            if not data:
                raise RuntimeError("restart serial closed")
            output.extend(data)
        if QEMU_SMP > 1:
            require(f"AETHER SMP scheduler enabled cpus={QEMU_SMP}".encode() in output,
                    "SMP scheduler was not enabled after restart")
        def action(name: str, arguments: dict) -> None:
            stream.write(json.dumps({"execute": name, "arguments": arguments}).encode() + b"\r\n")
            require("return" in reply(), f"restart QMP rejected {name}")
        def sample(x: int, y: int) -> tuple[int, int, int]:
            action("human-monitor-command", {"command-line": f"screendump {screenshot}"})
            frame = screenshot.read_bytes()
            header, offset = ppm_header(frame)
            width, height = map(int, header[1:3])
            return pixel(frame, offset, x, y, width, height)
        require(sample(10, 10) == (56, 37, 20), "saved amber theme was not loaded after reboot")
        for dx, dy in ((-100, -70), (-100, -70), (-96, -28)):
            action("input-send-event", {"events": [
                {"type": "rel", "data": {"axis": "x", "value": dx}},
                {"type": "rel", "data": {"axis": "y", "value": dy}}]})
            time.sleep(0.15)
        require(sample(8, 16) == (100, 181, 255), "restarted desktop did not hover the folder")
        for _ in range(3):
            require(sample(37, 28) == (16, 25, 35), "reduced motion did not persist")
            time.sleep(0.2)

        cursor = 0
        def wait_marker(marker: bytes) -> None:
            nonlocal cursor
            deadline = time.monotonic() + 15
            while output.find(marker, cursor) < 0:
                remaining = deadline - time.monotonic()
                if remaining <= 0:
                    raise TimeoutError(f"desktop launch did not produce {marker!r}: {output[-600:]!r}")
                serial.settimeout(min(0.3, remaining))
                try:
                    chunk = serial.recv(4096)
                except TimeoutError:
                    continue
                if not chunk:
                    raise RuntimeError("desktop launch serial closed")
                output.extend(chunk)
            cursor = output.index(marker, cursor) + len(marker)

        def click() -> None:
            for down in (True, False):
                action("input-send-event", {"events": [
                    {"type": "btn", "data": {"button": "left", "down": down}}]})
                time.sleep(0.1)

        def key(name: str) -> None:
            action("send-key", {"keys": [{"type": "qcode", "data": name}], "hold-time": 80})

        def move_down() -> None:
            action("input-send-event", {"events": [
                {"type": "rel", "data": {"axis": "y", "value": 54}}]})
            time.sleep(0.15)

        wait_marker(b"aether> ")
        serial.sendall(b"ver")
        wait_marker(b"ver")
        click()
        serial.sendall(b"sion\n")
        wait_marker(b"AETHER ABI v1")
        wait_marker(b"AETHER FILE MANAGER READY")
        key("q")
        wait_marker(b"AETHER FILE MANAGER CLOSED")
        move_down()
        click()
        wait_marker(b"AETHER SETTINGS READY")
        key("q")
        wait_marker(b"AETHER SETTINGS CLOSED")
        move_down()
        click()
        wait_marker(b"AETHER EDITOR READY")
        key("tab")
        time.sleep(0.15)
        key("q")
        wait_marker(b"AETHER EDITOR CLOSED")
    finally:
        if serial is not None:
            serial.close()
        if qmp is not None:
            qmp.close()
        if process.poll() is None:
            process.terminate()
            try:
                process.wait(timeout=3)
            except subprocess.TimeoutExpired:
                process.kill()
                process.wait()
        for path in (serial_path, qmp_path):
            path.unlink(missing_ok=True)


def main() -> int:
    require(1 <= QEMU_SMP <= 64, "AETHER_QEMU_SMP must be between 1 and 64")
    require(OVMF_CODE.is_file() and OVMF_VARS.is_file(), "OVMF firmware files not found")
    qemu = shutil.which(QEMU) if "/" not in QEMU else QEMU
    require(qemu is not None and Path(qemu).is_file(), "QEMU executable not found")
    bios_image = BUILD / "AETHER-UEFI.img"
    require(bios_image.is_file(), "build/AETHER-UEFI.img is missing; run make uefi-build")
    BUILD.mkdir(exist_ok=True)
    suffix = uuid.uuid4().hex
    output_dir = BUILD / f"user-compositor-{suffix}"
    output_dir.mkdir()
    image = BUILD / f"user-compositor-{suffix}.raw"
    vars_copy = BUILD / f"user-compositor-{suffix}.vars.fd"
    log = BUILD / f"user-compositor-{suffix}.serial.log"
    screenshot = output_dir / "user-compositor.ppm"
    serial_path = BUILD / f"uc-{suffix[:8]}.s"
    qmp_path = BUILD / f"uc-{suffix[:8]}.q"

    programs = (
        ("compositor_service.c", "compositor.aex", "compositor", "compositor"),
        ("window_demo_client.c", "window-demo.aex", "window-demo", "window-demo"),
        ("file_manager_client.c", "file-manager.aex", "file-manager.aex", "file-manager"),
        ("text_editor.c", "editor.aex", "editor", "editor"),
        ("settings.c", "settings.aex", "settings", "settings"),
    )
    for source, output, _, name in programs:
        libraries = [str(ROOT / "userspace/editor_buffer.c")] if name == "editor" else []
        subprocess.run([str(ROOT / "scripts/build-aex-c.sh"),
                        str(ROOT / "userspace" / source),
                        str(output_dir / output), name, *libraries], check=True)

    init_object = output_dir / "init.o"
    init_code = output_dir / "init.code"
    init_data = output_dir / "init.data"
    subprocess.run(["as", "--64", "-o", str(init_object), str(ROOT / "examples/init.S")],
                   check=True)
    subprocess.run(["objcopy", "-O", "binary", "--only-section=.text",
                    str(init_object), str(init_code)], check=True)
    subprocess.run(["objcopy", "-O", "binary", "--only-section=.data",
                    str(init_object), str(init_data)], check=True)
    subprocess.run([sys.executable, str(ROOT / "tools/aex.py"), "pack",
                    str(output_dir / "init.aex"), "--code", str(init_code),
                    "--data", str(init_data), "--bss-size", "0",
                    "--stack-pages", "2"], check=True, stdout=subprocess.DEVNULL)
    services_config = output_dir / "services.cfg"
    services_config.write_bytes(b"compositor\n")
    (output_dir / "sample.txt").write_bytes(b"abc\n")

    subprocess.run([sys.executable, str(ROOT / "tools/afs.py"), "format",
                    str(image), "--size-mib", "1"], check=True, stdout=subprocess.DEVNULL)
    for _, output, image_name, _ in programs:
        subprocess.run([sys.executable, str(ROOT / "tools/afs.py"), "put",
                        str(image), image_name, str(output_dir / output)], check=True,
                       stdout=subprocess.DEVNULL)
    for image_name in ("init.aex", "services.cfg", "sample.txt"):
        subprocess.run([sys.executable, str(ROOT / "tools/afs.py"), "put",
                        str(image), image_name, str(output_dir / image_name)], check=True,
                       stdout=subprocess.DEVNULL)
    long_directory = "documents-with-a-long-name-for-testing"
    long_path = long_directory + "/notes-with-another-long-name.txt"
    subprocess.run([sys.executable, str(ROOT / "tools/afs.py"), "mkdir",
                    str(image), long_directory], check=True, stdout=subprocess.DEVNULL)
    subprocess.run([sys.executable, str(ROOT / "tools/afs.py"), "put",
                    str(image), long_path, str(output_dir / "sample.txt")],
                   check=True, stdout=subprocess.DEVNULL)
    subprocess.run([sys.executable, str(ROOT / "tools/afs.py"), "check", str(image)],
                   check=True)
    shutil.copyfile(OVMF_VARS, vars_copy)

    qemu_command = [
        str(qemu), "-machine", "q35", "-cpu", QEMU_CPU, "-smp", str(QEMU_SMP), "-m", "256M",
        "-drive", f"if=pflash,unit=0,format=raw,readonly=on,file={OVMF_CODE}",
        "-drive", f"if=pflash,unit=1,format=raw,file={vars_copy}",
        "-drive", f"format=raw,file={bios_image},if=ide",
        "-drive", f"if=none,id=afs0,format=raw,file={image}",
        "-device", "virtio-blk-pci,drive=afs0,disable-modern=on",
        "-display", "none", "-chardev",
        f"socket,id=serial0,path={serial_path},server=on,wait=on",
        "-serial", "chardev:serial0", "-qmp",
        f"unix:{qmp_path},server=on,wait=off", "-monitor", "none",
        "-no-reboot", "-no-shutdown",
    ]
    process = None
    serial = qmp = None
    output = bytearray()
    try:
        with log.open("wb") as logfile:
            process = subprocess.Popen(qemu_command, stdout=logfile,
                                       stderr=subprocess.STDOUT)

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

            def qmp_action(execute: str, arguments: dict) -> None:
                command = {"execute": execute, "arguments": arguments}
                qmp_stream.write(json.dumps(command).encode() + b"\r\n")
                require("return" in qmp_read(), f"QMP rejected {execute}")

            def key(name: str) -> None:
                qmp_action("send-key", {"keys": [{"type": "qcode", "data": name}],
                                        "hold-time": 80})

            def pointer(events: list[dict]) -> None:
                qmp_action("input-send-event", {"events": events})

            def wait_serial(marker: bytes, timeout: float,
                            occurrences: int = 1) -> None:
                deadline = time.monotonic() + timeout
                while output.count(marker) < occurrences:
                    if process.poll() is not None:
                        raise RuntimeError(f"QEMU exited before serial marker {marker!r}")
                    remaining = deadline - time.monotonic()
                    if remaining <= 0:
                        raise TimeoutError(f"timed out waiting for {marker!r}")
                    serial.settimeout(min(0.2, remaining))
                    try:
                        chunk = serial.recv(4096)
                    except TimeoutError:
                        continue
                    if not chunk:
                        raise RuntimeError("QEMU closed the serial connection")
                    output.extend(chunk)
                    logfile.write(chunk)
                    logfile.flush()

            def capture(path: Path) -> bytes:
                command = {"execute": "human-monitor-command", "arguments":
                           {"command-line": f"screendump {path}"}}
                qmp_stream.write(json.dumps(command).encode() + b"\r\n")
                require("return" in qmp_read(), "QEMU screenshot command failed")
                deadline = time.monotonic() + 5
                while not path.is_file() and time.monotonic() < deadline:
                    time.sleep(0.05)
                require(path.is_file(), "QEMU did not save framebuffer screenshot")
                return path.read_bytes()

            def wait_pixel_value(x: int, y: int,
                                 expected: tuple[int, int, int]) -> None:
                deadline = time.monotonic() + 5
                while time.monotonic() < deadline:
                    frame = capture(screenshot)
                    frame_header, frame_offset = ppm_header(frame)
                    frame_width, frame_height = map(int, frame_header[1:3])
                    if pixel(frame, frame_offset, x, y,
                             frame_width, frame_height) == expected:
                        return
                    time.sleep(0.05)
                raise AssertionError(
                    f"pixel ({x}, {y}) did not become {expected}")

            def wait_frame_color(expected: tuple[int, int, int]) -> None:
                deadline = time.monotonic() + 5
                target = bytes(expected)
                while time.monotonic() < deadline:
                    frame = capture(screenshot)
                    _, frame_offset = ppm_header(frame)
                    pixels = frame[frame_offset:]
                    if any(pixels[index:index + 3] == target
                           for index in range(0, len(pixels), 3)):
                        return
                    time.sleep(0.05)
                raise AssertionError(f"pixel color {expected} did not appear")

            wait_serial(b"AETHER AFS user session started", 25)
            if os.environ.get("AETHER_EXPECT_IOAPIC"):
                require(b"AETHER external interrupts: I/O APIC" in output,
                        "I/O APIC was not selected for input")
            wait_serial(b"service started", 10)
            wait_serial(b"AETHER USER COMPOSITOR SERVICE READY", 10)
            if QEMU_SMP > 1:
                require(f"AETHER SMP scheduler enabled cpus={QEMU_SMP}".encode() in output,
                        "SMP scheduler was not enabled")
            cursor_frame = capture(screenshot)
            cursor_header, cursor_offset = ppm_header(cursor_frame)
            cursor_width, cursor_height, cursor_maximum = map(int, cursor_header[1:])
            require(cursor_maximum == 255 and cursor_width >= 500 and
                    cursor_height >= 300, "unexpected cursor screenshot dimensions")
            require(pixel(cursor_frame, cursor_offset, 320, 200,
                          cursor_width, cursor_height) == (0, 0, 0),
                    "compositor cursor tip was not rendered")
            require(pixel(cursor_frame, cursor_offset, 321, 202,
                          cursor_width, cursor_height) == (255, 255, 255),
                    "compositor cursor fill was not rendered")
            def move_pointer(dx: int, dy: int) -> None:
                pointer([{"type": "rel", "data": {"axis": "x", "value": dx}},
                         {"type": "rel", "data": {"axis": "y", "value": dy}}])
                time.sleep(0.15)

            wait_pixel_value(37, 28, (16, 25, 35))
            for dx, dy in ((-100, -70), (-100, -70), (-96, -28)):
                move_pointer(dx, dy)
            wait_pixel_value(8, 16, (100, 181, 255))
            wait_pixel_value(37, 28, (255, 216, 121))
            for dx, dy in ((100, 70), (100, 70), (96, 28)):
                move_pointer(dx, dy)
            wait_pixel_value(320, 200, (0, 0, 0))
            wait_pixel_value(37, 28, (16, 25, 35))
            wait_serial(b"aether> ", 10)
            serial.sendall(b"start window-demo\n")
            wait_serial(b"AETHER USER COMPOSITOR WINDOW READY", 10)
            data = capture(screenshot)
            header, pixel_offset = ppm_header(data)
            require(header[0] == "P6", "QEMU screenshot is not RGB PPM")
            width, height, maximum = map(int, header[1:])
            require(maximum == 255 and width >= 500 and height >= 300,
                    "unexpected UEFI framebuffer dimensions")
            require(len(data) == pixel_offset + width * height * 3,
                    "QEMU framebuffer screenshot is truncated")
            require(pixel(data, pixel_offset, 332, 223, width, height) == (255, 0, 255),
                    "user compositor did not render the moved magenta window pixel")
            require(pixel(data, pixel_offset, 321, 336, width, height) == (255, 255, 0),
                    "user compositor did not render the maximum-height edge pixel")
            require(pixel(data, pixel_offset, 440, 217, width, height) == (0, 255, 255),
                    "user compositor did not render the maximum-width edge pixel")
            require(pixel(data, pixel_offset, 433, 329, width, height) == (255, 80, 0),
                    "user compositor did not render content beside the resize grip")
            require(pixel(data, pixel_offset, 502, 205, width, height) == wallpaper_pixel(502, 205),
                    "window move did not restore the old desktop pixel")

            pointer([{"type": "rel", "data": {"axis": "x", "value": 1}},
                     {"type": "rel", "data": {"axis": "y", "value": 0}}])
            deadline = time.monotonic() + 3
            cursor_moved = False
            while time.monotonic() < deadline:
                moved_cursor = capture(screenshot)
                moved_header, moved_offset = ppm_header(moved_cursor)
                moved_width, moved_height = map(int, moved_header[1:3])
                cursor_moved = (
                    pixel(moved_cursor, moved_offset, 320, 200,
                          moved_width, moved_height) == (16, 21, 28) and
                    pixel(moved_cursor, moved_offset, 321, 200,
                          moved_width, moved_height) == (0, 0, 0) and
                    pixel(moved_cursor, moved_offset, 332, 223,
                          moved_width, moved_height) == (255, 0, 255))
                if cursor_moved:
                    break
                time.sleep(0.05)
            require(cursor_moved,
                    "cursor move, old-position restore, or window redraw did not appear in GOP")

            serial.sendall(b"start window-demo\n")
            wait_serial(b"AETHER USER COMPOSITOR WINDOW READY", 10, 2)
            pointer([{"type": "rel", "data": {"axis": "x", "value": 1}},
                     {"type": "rel", "data": {"axis": "y", "value": 5}}])
            time.sleep(0.1)
            pointer([{"type": "btn", "data": {"down": True,
                                                   "button": "left"}}])
            wait_serial(b"AETHER USER WINDOW FOCUS LOST", 5)
            wait_serial(b"AETHER USER WINDOW FOCUS GAINED", 5)
            wait_serial(b"AETHER USER WINDOW MOUSE LEFT RECEIVED", 5)
            pointer([{"type": "rel", "data": {"axis": "x", "value": 20}},
                     {"type": "rel", "data": {"axis": "y", "value": 15}}])
            wait_serial(b"AETHER USER WINDOW MOUSE MOVE RECEIVED", 5, 2)
            pointer([{"type": "btn", "data": {"down": True,
                                                   "button": "wheel-up"}}])
            wait_frame_color((1, 2, 3))
            wait_pixel_value(360, 216, (40, 90, 156))
            wait_pixel_value(328, 203, (230, 241, 250))
            wait_pixel_value(325, 210, (66, 75, 87))
            wait_pixel_value(350, 238, (255, 0, 255))
            pointer([{"type": "btn", "data": {"down": False,
                                                   "button": "left"}}])
            pointer([{"type": "rel", "data": {"axis": "x", "value": 114}},
                     {"type": "rel", "data": {"axis": "y", "value": 126}}])
            wait_pixel_value(454, 345, (183, 194, 208))
            pointer([{"type": "btn", "data": {"down": True,
                                                   "button": "left"}}])
            pointer([{"type": "rel", "data": {"axis": "x", "value": -20}},
                     {"type": "rel", "data": {"axis": "y", "value": -15}}])
            wait_pixel_value(441, 330, (16, 21, 28))
            wait_pixel_value(461, 352, wallpaper_pixel(461, 352))
            wait_pixel_value(350, 238, (255, 0, 255))
            wait_pixel_value(453, 344, wallpaper_pixel(453, 344))
            pointer([{"type": "rel", "data": {"axis": "x", "value": 20}},
                     {"type": "rel", "data": {"axis": "y", "value": 15}}])
            wait_pixel_value(453, 344, wallpaper_pixel(453, 344))
            pointer([{"type": "btn", "data": {"down": False,
                                                   "button": "left"}}])
            pointer([{"type": "rel", "data": {"axis": "x", "value": -100}},
                     {"type": "rel", "data": {"axis": "y", "value": -100}}])
            time.sleep(0.1)
            key("z")
            wait_serial(b"AETHER USER WINDOW KEY z RECEIVED", 8)
            wait_serial(b"AETHER USER WINDOW INVALID RESIZE REJECTED", 5)
            wait_pixel_value(461, 330, (16, 21, 28))
            wait_pixel_value(453, 344, wallpaper_pixel(453, 344))
            wait_pixel_value(350, 238, (255, 0, 255))
            key("x")
            wait_serial(b"AETHER USER WINDOW RESIZE REQUEST OK", 5)
            key("t")
            wait_serial(b"AETHER DESKTOP THEME DENIED", 5)
            wait_pixel_value(431, 300, (16, 21, 28))
            wait_pixel_value(453, 344, wallpaper_pixel(453, 344))
            wait_pixel_value(350, 238, (255, 0, 255))
            key("q")
            wait_serial(b"AETHER USER WINDOW CLIENT EXIT KEY RECEIVED", 5)
            wait_serial(b"AETHER USER WINDOW FOCUS GAINED", 5, 2)
            serial.sendall(b"reap\n")
            wait_serial(b"reaped exited children", 8)
            pointer([{"type": "rel", "data": {"axis": "x", "value": 1}},
                     {"type": "rel", "data": {"axis": "y", "value": 0}}])
            pointer([{"type": "btn", "data": {"down": True,
                                                   "button": "left"}}])
            wait_serial(b"AETHER USER WINDOW MOUSE MOVE RECEIVED", 5, 2)
            wait_serial(b"AETHER USER WINDOW FOCUS GAINED", 5, 2)
            wait_serial(b"AETHER USER WINDOW MOUSE LEFT RECEIVED", 5, 2)
            pointer([{"type": "btn", "data": {"down": False,
                                                   "button": "left"}}])
            time.sleep(0.1)
            key("z")
            wait_serial(b"AETHER USER WINDOW KEY z RECEIVED", 8, 2)
            key("x")
            wait_serial(b"AETHER USER WINDOW RESIZE REQUEST OK", 5, 2)
            key("q")
            wait_serial(b"AETHER USER WINDOW CLIENT EXIT KEY RECEIVED", 5, 2)
            wait_pixel_value(333, 223, wallpaper_pixel(333, 223))
            serial.sendall(b"reap\n")
            wait_serial(b"reaped exited children", 8, 2)

            for client_number in range(3, 6):
                serial.sendall(b"start window-demo\n")
                wait_serial(b"AETHER USER COMPOSITOR WINDOW READY", 10,
                            client_number)
                pointer([{"type": "rel", "data": {"axis": "x", "value": 1}},
                         {"type": "rel", "data": {"axis": "y", "value": 0}}])
                time.sleep(0.1)
                pointer([{"type": "btn", "data": {"down": True,
                                                       "button": "left"}}])
                wait_serial(b"AETHER USER WINDOW MOUSE MOVE RECEIVED", 5,
                            client_number)
                wait_serial(b"AETHER USER WINDOW FOCUS GAINED", 5,
                            client_number)
                wait_serial(b"AETHER USER WINDOW MOUSE LEFT RECEIVED", 5,
                            client_number)
                pointer([{"type": "btn", "data": {"down": False,
                                                       "button": "left"}}])
                time.sleep(0.1)
                key("z")
                wait_serial(b"AETHER USER WINDOW KEY z RECEIVED", 8,
                            client_number)
                key("x")
                wait_serial(b"AETHER USER WINDOW RESIZE REQUEST OK", 5,
                            client_number)
                key("q")
                wait_serial(b"AETHER USER WINDOW CLIENT EXIT KEY RECEIVED", 5,
                            client_number)
                time.sleep(0.1)
                wait_pixel_value(333, 223, wallpaper_pixel(333, 223))
                serial.sendall(b"reap\n")
                wait_serial(b"reaped exited children", 8, client_number)

            serial.sendall(b"start file-manager.aex\n")
            wait_serial(b"AETHER FILE MANAGER AFS ACCESS FAILED", 10)
            serial.sendall(b"wait 2\n")
            wait_serial(b"wait failed", 8)

            before_files = image.read_bytes()
            serial.sendall(b"start-read file-manager.aex\n")
            wait_serial(b"AETHER FILE MANAGER READY", 10)
            wait_pixel_value(50, 99, (40, 90, 156))
            key("j")
            wait_pixel_value(46, 115, (40, 90, 156))
            key("ret")
            wait_serial(b"AETHER FILE MANAGER OPENED window-demo", 5)
            def preview_pixels():
                frame = capture(screenshot)
                header, offset = ppm_header(frame)
                width, height = map(int, header[1:3])
                left, right = 177 * width // 640, 329 * width // 640
                top, bottom = 96 * height // 400, 157 * height // 400
                return b"".join(frame[offset + (y * width + left) * 3:
                                      offset + (y * width + right) * 3]
                                for y in range(top, bottom))
            first_preview = preview_pixels()
            key("n")
            wait_serial(b"AETHER FILE MANAGER NEXT", 5)
            second_preview = preview_pixels()
            require(first_preview != second_preview, "file preview did not advance")
            key("p")
            wait_serial(b"AETHER FILE MANAGER PREV", 5)
            require(first_preview == preview_pixels(), "file preview did not restore the previous page")
            def relative(dx, dy):
                pointer([{"type": "rel", "data": {"axis": "x", "value": dx}},
                         {"type": "rel", "data": {"axis": "y", "value": dy}}])
                time.sleep(0.15)
            for _ in range(8):
                relative(-100, -100)
            for dx, dy in ((100, 0), (100, 0), (50, 0), (0, 100), (0, 66)):
                relative(dx, dy)
            for down in (True, False):
                pointer([{"type": "btn", "data": {"button": "left", "down": down}}])
                time.sleep(0.15)
            wait_serial(b"AETHER FILE MANAGER NEXT", 8, 2)
            require(first_preview != preview_pixels(), "mouse next did not advance")
            for dx, dy in ((-49, 0),):
                relative(dx, dy)
            for down in (True, False):
                pointer([{"type": "btn", "data": {"button": "left", "down": down}}])
                time.sleep(0.15)
            wait_serial(b"AETHER FILE MANAGER PREV", 8, 2)
            require(first_preview == preview_pixels(), "mouse previous did not restore the page")
            for _ in range(6):
                key("j")
                time.sleep(0.2)
            key("ret")
            wait_serial(b"AETHER FILE MANAGER OPENED sample.txt", 20)
            wait_pixel_value(178, 96, (220, 231, 239))
            key("q")
            wait_serial(b"AETHER FILE MANAGER CLOSED", 5)
            require(image.read_bytes() == before_files, "read-only file browsing modified the AFS image")
            serial.sendall(b"wait 2\n")
            wait_serial(b"selected child exited successfully", 8)

            serial.sendall(b"edit sample.txt\n")
            wait_serial(b"AETHER EDITOR READY", 20)
            wait_pixel_value(87, 108, (100, 181, 255))
            key("x")
            key("tab")
            key("s")
            wait_serial(b"AETHER EDITOR SAVED", 20)
            key("q")
            wait_serial(b"AETHER EDITOR CLOSED", 20)
            serial.sendall(b"wait 2\n")
            wait_serial(b"selected child exited successfully", 8, 2)
            serial.sendall(b"cat sample.txt\n")
            wait_serial(b"xabc", 10)

            serial.sendall(b"edit new.txt\n")
            wait_serial(b"AETHER EDITOR READY", 20, 2)
            key("a")
            key("tab")
            key("s")
            wait_serial(b"AETHER EDITOR SAVED", 20, 2)
            key("tab")
            key("b")
            key("tab")
            key("q")
            key("q")
            wait_serial(b"AETHER EDITOR CLOSED", 20, 2)
            serial.sendall(b"wait 2\n")
            wait_serial(b"selected child exited successfully", 8, 3)
            serial.sendall(b"cat new.txt\n")
            wait_serial(b"cat new.txt\r\naaether> ", 10)
            contents = output.split(b"cat new.txt\r\n")[-1].split(b"aether> ")[0]
            require(contents == b"a", "new file or discarded edit differs from expected contents")

            serial.sendall(("edit " + long_path + "\n").encode())
            wait_serial(b"AETHER EDITOR READY", 20, 3)
            key("x")
            key("tab")
            key("s")
            wait_serial(b"AETHER EDITOR SAVED", 20, 3)
            key("q")
            wait_serial(b"AETHER EDITOR CLOSED", 20, 3)
            serial.sendall(b"wait 2\n")
            wait_serial(b"selected child exited successfully", 8, 4)
            serial.sendall(("cat " + long_path + "\n").encode())
            wait_serial(b"xabc", 10, 2)

            serial.sendall(b"start settings\n")
            wait_serial(b"AETHER SETTINGS STORAGE FAILED", 10)
            serial.sendall(b"wait 2\n")
            wait_serial(b"wait failed", 8, 2)
            serial.sendall(b"settings\n")
            wait_serial(b"AETHER SETTINGS READY", 20)
            key("2")
            key("m")
            key("s")
            wait_serial(b"AETHER SETTINGS APPLIED", 30)
            wait_pixel_value(10, 10, (22, 54, 43))
            key("q")
            wait_serial(b"AETHER SETTINGS CLOSED", 15)
            serial.sendall(b"wait 2\n")
            wait_serial(b"selected child exited successfully", 8, 4)
            serial.sendall(b"cat desktop.cfg\n")
            wait_serial(b"theme=forest\r\nmotion=off\r\n", 10)
            serial.sendall(b"settings\n")
            wait_serial(b"AETHER SETTINGS READY", 20, 2)
            wait_pixel_value(116, 152, (40, 90, 156))
            key("3")
            key("s")
            wait_serial(b"AETHER SETTINGS APPLIED", 30, 2)
            wait_pixel_value(10, 10, (56, 37, 20))
            key("q")
            wait_serial(b"AETHER SETTINGS CLOSED", 15, 2)
            serial.sendall(b"wait 2\n")
            wait_serial(b"selected child exited successfully", 8, 5)

            serial.sendall(b"stop 1\n")
            wait_serial(b"child stopped", 8)
            serial.sendall(b"reap\n")
            wait_serial(b"reaped exited children", 8)
            serial.sendall(b"exit\n")
            wait_serial(b"AETHER AFS user session ended", 8)
            require(b"AETHER IPC blocking receives=" in output,
                    "kernel did not report IPC blocking receive accounting")
    except Exception as error:
        print(f"UEFI user compositor test failed: {error}", file=sys.stderr)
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
    restart_screenshot = output_dir / "desktop-restart.ppm"
    verify_desktop_restart(qemu_command, serial_path, qmp_path, restart_screenshot)
    capture_dir = os.environ.get("AETHER_USER_COMPOSITOR_CAPTURE")
    if capture_dir:
        destination = Path(capture_dir)
        destination.mkdir(parents=True, exist_ok=True)
        shutil.copyfile(screenshot, destination / "user-compositor.ppm")
        shutil.copyfile(restart_screenshot, destination / "desktop-restart.ppm")
        print(f"UEFI user compositor service passed; screenshots saved in {destination}")
    else:
        print("UEFI user compositor service passed; framebuffer checks completed")
    for path in (image, vars_copy, log):
        path.unlink(missing_ok=True)
    shutil.rmtree(output_dir)
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
