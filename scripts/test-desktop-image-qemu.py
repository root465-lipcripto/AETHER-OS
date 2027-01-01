#!/usr/bin/env python3
"""Launch the desktop applications from the actual development volume."""
import argparse
import json
import os
from pathlib import Path
import runpy
import shutil
import socket
import subprocess
import tempfile
import time

ROOT = Path(__file__).resolve().parents[1]
ppm = runpy.run_path(str(ROOT / "scripts/test-uefi-user-compositor.py"))


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--system-disk", action="store_true",
                        help="boot the GPT system disk instead of separate development images")
    parser.add_argument("--bios", action="store_true", help="boot the system disk through BIOS")
    parser.add_argument("--system-disk-image", type=Path,
                        default=ROOT / "build/AETHER-system.raw",
                        help="use this system disk image without rebuilding it")
    parser.add_argument("--power-command", choices=("poweroff", "reboot"),
                        default="poweroff",
                        help="system-control command to verify at the end of the session")
    parser.add_argument("--afs-image", type=Path, default=ROOT / "build/AETHER-desktop.afs",
                        help="use this AFS image without rebuilding it")
    args = parser.parse_args()
    if args.bios and not args.system_disk:
        parser.error("--bios requires --system-disk")
    qemu = os.environ.get("AETHER_QEMU", "qemu-system-x86_64")
    code = os.environ.get("AETHER_OVMF_CODE", "/usr/share/edk2/ovmf/OVMF_CODE.fd")
    variables = os.environ.get("AETHER_OVMF_VARS", "/usr/share/edk2/ovmf/OVMF_VARS.fd")
    with tempfile.TemporaryDirectory(dir=ROOT / "build", prefix="desktop-") as temporary:
        work = Path(temporary)
        if not args.bios:
            shutil.copyfile(variables, work / "vars.fd")
        serial = work / "serial.log"
        qmp = work / "q"
        command = [qemu, "-machine", "pc" if args.bios else "q35", "-cpu", os.environ.get("AETHER_QEMU_CPU", "EPYC-v4"),
                   "-smp", "1", "-m", "256M", "-display", "none", "-monitor", "none",
                   "-serial", f"file:{serial}", "-qmp", f"unix:{qmp},server=on,wait=off"]
        if not args.bios:
            command += ["-drive", f"if=pflash,unit=0,format=raw,readonly=on,file={code}",
                        "-drive", f"if=pflash,unit=1,format=raw,file={work / 'vars.fd'}"]
        if args.system_disk:
            command += ["-drive", f"if=none,id=system,format=raw,snapshot=on,file={args.system_disk_image}",
                        "-device", "virtio-blk-pci,drive=system,disable-legacy=on,bootindex=1"]
        else:
            command += ["-drive", f"format=raw,snapshot=on,file={ROOT / 'build/AETHER-UEFI.img'},if=ide",
                        "-drive", f"if=none,id=afs0,format=raw,snapshot=on,file={args.afs_image}",
                        "-device", "virtio-blk-pci,drive=afs0,disable-modern=on"]
        command += ["-no-reboot", "-no-shutdown"]
        with (work / "errors").open("wb") as errors:
            process = subprocess.Popen(command, stdout=errors, stderr=errors)
            try:
                def wait_for(marker, count=1):
                    deadline = time.monotonic() + 40
                    while time.monotonic() < deadline and process.poll() is None:
                        data = serial.read_bytes() if serial.exists() else b""
                        if data.count(marker) >= count:
                            return
                        time.sleep(0.1)
                    if marker == b"AETHER TERMINAL PIPELINE OK" and os.environ.get("AETHER_DESKTOP_DEBUG"):
                        shutil.copyfile(capture(), ROOT / "build/desktop-pipeline-debug.ppm")
                    if marker == b"AETHER TERMINAL PROCESS LIST READY" and os.environ.get("AETHER_DESKTOP_DEBUG"):
                        shutil.copyfile(capture(), ROOT / "build/desktop-process-list-debug.ppm")
                    raise AssertionError(f"Missing {marker!r}: {data[-1500:]!r}")

                wait_for(b"AETHER USER COMPOSITOR SERVICE READY")
                wait_for(b"AETHER SERVICE SUPERVISOR READY")
                wait_for(b"AETHER IID SECRET READY")
                if args.bios:
                    wait_for(b"AETHER VBE framebuffer handoff: PASS")
                with socket.socket(socket.AF_UNIX, socket.SOCK_STREAM) as connection:
                    connection.settimeout(10)
                    connection.connect(str(qmp))
                    with connection.makefile("rwb", buffering=0) as stream:
                        def reply():
                            while True:
                                line = stream.readline()
                                if not line:
                                    raise RuntimeError("QMP closed")
                                message = json.loads(line)
                                if "event" not in message:
                                    return message

                        if "QMP" not in reply():
                            raise RuntimeError("Missing QMP greeting")

                        def action(name, arguments):
                            stream.write(json.dumps({"execute": name, "arguments": arguments}).encode() + b"\r\n")
                            response = reply()
                            if "return" not in response:
                                raise RuntimeError(response)
                            return response["return"]

                        def move(dx, dy):
                            action("input-send-event", {"events": [
                                {"type": "rel", "data": {"axis": "x", "value": dx}},
                                {"type": "rel", "data": {"axis": "y", "value": dy}}]})
                            time.sleep(0.15)

                        def click():
                            for down in (True, False):
                                action("input-send-event", {"events": [
                                    {"type": "btn", "data": {"button": "left", "down": down}}]})
                                time.sleep(0.1)

                        def key(name):
                            action("send-key", {"keys": [{"type": "qcode", "data": name}], "hold-time": 80})

                        def capture():
                            shot = work / "screen.ppm"
                            action("human-monitor-command", {"command-line": f"screendump {shot}"})
                            return shot

                        def sample(x, y):
                            frame = capture().read_bytes()
                            header, offset = ppm["ppm_header"](frame)
                            return ppm["pixel"](frame, offset, x, y, int(header[1]), int(header[2]))

                        def terminal_history_signature():
                            frame = capture().read_bytes()
                            header, offset = ppm["ppm_header"](frame)
                            width, height = map(int, header[1:3])
                            left, right = 170, min(730, width)
                            top, bottom = 145, min(390, height)
                            return b"".join(frame[offset + (y * width + left) * 3:
                                                  offset + (y * width + right) * 3]
                                           for y in range(top, bottom))

                        def border(y):
                            return sample(8, y)

                        def save_capture(name):
                            destination = (os.environ.get("AETHER_SETTINGS_CAPTURE")
                                           if name == "aether-settings-storage" else
                                           os.environ.get("AETHER_DESKTOP_CAPTURE"))
                            if destination:
                                from PIL import Image
                                with Image.open(capture()) as image:
                                    image.save(Path(destination) / (name + ".png"))

                        def wait_color(x, y, color):
                            deadline = time.monotonic() + 8
                            while time.monotonic() < deadline:
                                if sample(x, y) == color:
                                    return
                                time.sleep(0.1)
                            if os.environ.get("AETHER_DESKTOP_DEBUG"):
                                shutil.copyfile(capture(), ROOT / "build/desktop-debug.ppm")
                                print("Serial tail:", serial.read_bytes()[-2500:], flush=True)
                            raise AssertionError(f"Pixel {(x, y)} did not become {color}, got {sample(x, y)}")

                        def wait_border(y, highlighted):
                            deadline = time.monotonic() + 8
                            while time.monotonic() < deadline:
                                if (border(y) == (100, 181, 255)) == highlighted:
                                    return
                                time.sleep(0.1)
                            raise AssertionError(f"Icon hover at y={y} did not change, got {border(y)}")

                        action("qmp_capabilities", {})
                        from desktop_reference import wallpaper_pixel
                        for x, y in ((500, 100), (100, 120), (220, 210), (350, 280),
                                     (500, 300), (600, 40), (639, 369)):
                            wait_color(x, y, wallpaper_pixel(x, y))
                        wait_color(300, 370, (66, 101, 125))
                        save_capture("aether-desktop-iceberg")
                        for dx, dy in ((-100, -70), (-100, -70), (-96, -28)):
                            move(dx, dy)
                        for index, application in enumerate((b"FILE MANAGER", b"SETTINGS", b"EDITOR")):
                            if index:
                                move(0, 54)
                                wait_border(16 + (index - 1) * 54, False)
                            wait_border(16 + index * 54, True)
                            click()
                            wait_for(b"AETHER " + application + b" READY")
                            if application == b"SETTINGS":
                                wait_for(b"AETHER SETTINGS STORAGE READY")
                            if application == b"EDITOR":
                                key("tab")
                                time.sleep(0.15)
                            key("q")
                            wait_for(b"AETHER " + application + b" CLOSED")
                        move(0, 54)
                        wait_border(16 + 2 * 54, False)
                        wait_border(16 + 3 * 54, True)
                        click()
                        wait_for(b"AETHER BROWSER READY")
                        key("q")
                        wait_for(b"AETHER BROWSER CLOSED")
                        move(100, 70)
                        wait_border(16 + 3 * 54, False)
                        for index, application in enumerate((b"FILE MANAGER", b"SETTINGS", b"EDITOR")):
                            key(f"f{index + 1}")
                            wait_for(b"AETHER " + application + b" READY", 2)
                            if application == b"EDITOR":
                                key("tab")
                                time.sleep(0.15)
                            key("q")
                            wait_for(b"AETHER " + application + b" CLOSED", 2)
                        key("f1")
                        wait_for(b"AETHER FILE MANAGER READY", 3)
                        key("f2")
                        wait_for(b"AETHER SETTINGS READY", 3)
                        wait_for(b"AETHER SETTINGS STORAGE READY", 3)
                        save_capture("aether-settings-storage")
                        key("r")
                        wait_for(b"AETHER SETTINGS STORAGE REFRESHED")
                        key("q")
                        wait_for(b"AETHER SETTINGS CLOSED", 3)
                        key("q")
                        wait_for(b"AETHER FILE MANAGER CLOSED", 3)
                        # The fourth shortcut and launcher entry open the same browser.
                        key("f4")
                        wait_for(b"AETHER BROWSER READY", 2)
                        key("q")
                        wait_for(b"AETHER BROWSER CLOSED", 2)
                        # Exercise the native arcade through the desktop shortcut.
                        key("f6")
                        wait_for(b"AETHER ARCADE READY")
                        save_capture("aether-arcade")
                        for number, marker in (("1", b"CARS"), ("2", b"RUNNER"), ("3", b"PULSES")):
                            key(number)
                            wait_for(b"AETHER ARCADE " + marker + b" STARTED")
                            key("spc")
                            key("p")
                            key("p")
                            key("esc")
                            time.sleep(0.2)
                        key("q")
                        wait_for(b"AETHER ARCADE CLOSED")
                        # Exercise the native terminal, captured child output and AFS.
                        key("f5")
                        wait_for(b"AETHER TERMINAL READY")
                        def type_text(text):
                            special = {"-": ("minus",), ".": ("dot",), "/": ("slash",),
                                       "|": ("shift", "backslash"), "$": ("shift", "4"),
                                       ">": ("shift", "dot"),
                                       "<": ("shift", "comma")}
                            previous = None
                            for character in text:
                                if character == previous:
                                    time.sleep(0.1)
                                if character in special:
                                    chord(*special[character])
                                else:
                                    key("spc" if character == " " else character)
                                previous = character
                        def chord(*names):
                            action("send-key", {"keys": [{"type": "qcode", "data": name}
                                                        for name in names], "hold-time": 80})
                        type_text("ps")
                        key("ret")
                        wait_for(b"AETHER TERMINAL PROCESS LIST READY")
                        type_text("free")
                        key("ret")
                        wait_for(b"AETHER TERMINAL MEMORY INFO READY")
                        type_text("run task-capabilities-denied")
                        key("ret")
                        wait_for(b"AETHER TERMINAL PROGRAM EXIT OK")
                        type_text("clear")
                        key("ret")
                        type_text("mkdir termtest")
                        key("ret")
                        wait_for(b"AETHER TERMINAL DIRECTORY CREATED")
                        type_text("cd termtest")
                        key("ret")
                        type_text("mkdir nested")
                        key("ret")
                        wait_for(b"AETHER TERMINAL DIRECTORY CREATED", 2)
                        type_text("run hello world")
                        key("ret")
                        wait_for(b"AETHER TERMINAL PROGRAM EXIT OK", 2)
                        # The first glyph of the captured word "world" is painted
                        # in the output row after the submitted command.
                        wait_color(111, 166, (216, 227, 239))
                        save_capture("aether-terminal")
                        key("up")
                        key("ret")
                        wait_for(b"AETHER TERMINAL PROGRAM EXIT OK", 3)
                        type_text("run readline")
                        key("ret")
                        type_text("samplx")
                        key("backspace")
                        key("e")
                        key("ret")
                        wait_for(b"AETHER TERMINAL PROGRAM EXIT OK", 4)
                        # Match the rendered word after "You entered: " to prove
                        # that the child received the edited input.
                        glyphs = {
                            "s": (0, 3, 6, 3, 6), "a": (0, 3, 5, 5, 3),
                            "m": (0, 0, 7, 7, 5), "p": (0, 6, 5, 6, 4),
                            "l": (6, 2, 2, 2, 3), "e": (0, 2, 5, 6, 3),
                        }
                        def wait_input_word():
                            deadline = time.monotonic() + 8
                            while time.monotonic() < deadline:
                                frame = capture().read_bytes()
                                header, offset = ppm["ppm_header"](frame)
                                def ink(x, y):
                                    return ppm["pixel"](frame, offset, x, y, int(header[1]),
                                                        int(header[2])) == (216, 227, 239)
                                for row in range(13):
                                    y = 102 + row * 15
                                    if all(ink(111 + (13 + i) * 8 + bit * 2, y + line * 2)
                                           == bool(glyphs[c][line] & (1 << (2 - bit)))
                                           for i, c in enumerate("sample")
                                           for line in range(5) for bit in range(3)):
                                        return
                                time.sleep(0.1)
                            raise AssertionError("Edited child input was not rendered")
                        wait_input_word()
                        save_capture("aether-terminal-input")
                        type_text("run readline")
                        key("ret")
                        chord("ctrl", "d")
                        wait_for(b"AETHER TERMINAL PROGRAM EXIT OK", 5)
                        type_text("run stream generate 100000 | run stream copy | run stream check 100000")
                        key("ret")
                        wait_for(b"AETHER TERMINAL PIPELINE OK", 1)
                        type_text("run stream generate 20000 > payload")
                        key("ret")
                        wait_for(b"AETHER TERMINAL PIPELINE OK", 2)
                        type_text("run stream check 20000 < payload")
                        key("ret")
                        wait_for(b"AETHER TERMINAL PIPELINE OK", 3)
                        type_text("echo alpha > notes")
                        key("ret")
                        wait_for(b"AETHER TERMINAL PIPELINE OK", 4)
                        type_text("set destination notes")
                        key("ret")
                        type_text("echo beta >> $destination")
                        key("ret")
                        wait_for(b"AETHER TERMINAL PIPELINE OK", 5)
                        type_text("set operation count")
                        key("ret")
                        type_text("cat $destination | run stream $operation")
                        key("ret")
                        wait_for(b"AETHER TERMINAL PIPELINE OK", 6)
                        type_text("set prompt hello terminal")
                        key("ret")
                        type_text("echo $prompt")
                        key("ret")
                        type_text("source /terminal-demo.aesh")
                        key("ret")
                        wait_for(b"AETHER TERMINAL SCRIPT COMPLETE")
                        wait_for(b"AETHER TERMINAL DIRECTORY CREATED", 5)
                        key("up")
                        key("down")

                        def stable_terminal_history():
                            previous = terminal_history_signature()
                            deadline = time.monotonic() + 5
                            while time.monotonic() < deadline:
                                time.sleep(0.15)
                                current = terminal_history_signature()
                                if current == previous:
                                    return current
                                previous = current
                            raise AssertionError("Terminal history did not settle after input")

                        def wait_terminal_history_change(previous, description):
                            deadline = time.monotonic() + 5
                            while time.monotonic() < deadline:
                                current = terminal_history_signature()
                                if current != previous:
                                    return current
                                time.sleep(0.15)
                            raise AssertionError(f"{description} did not change visible terminal history")

                        history_bottom = stable_terminal_history()
                        key("pgup")
                        history_page_up = wait_terminal_history_change(history_bottom, "PageUp")
                        key("pgdn")
                        wait_terminal_history_change(history_page_up, "PageDown")
                        chord("ctrl", "d")
                        wait_for(b"AETHER TERMINAL CLOSED")
                        move(-100, -16)
                        wait_border(16 + 4 * 54, True)
                        click()
                        wait_for(b"AETHER TERMINAL READY", 2)
                        chord("ctrl", "d")
                        wait_for(b"AETHER TERMINAL CLOSED", 2)
                        move(100, 16)
                        # Open the launcher from the taskbar, then switch windows
                        # through their taskbar buttons.
                        move(-84, 80)
                        move(0, 95)
                        click()
                        wait_color(5, 192, (66, 101, 125))
                        save_capture("aether-launcher")
                        # Search the app list from the keyboard and launch the
                        # filtered result without needing a mouse selection.
                        type_text("term")
                        # The PS/2 input queue is asynchronous. At this pixel,
                        # the final M in TERM is lit; the placeholder and every
                        # shorter prefix leave it dark.
                        wait_color(30, 208, (230, 241, 250))
                        save_capture("aether-launcher-search")
                        key("ret")
                        wait_for(b"AETHER TERMINAL READY", 3)
                        chord("ctrl", "d")
                        wait_for(b"AETHER TERMINAL CLOSED", 3)
                        move(0, 100)
                        click()
                        wait_color(5, 192, (66, 101, 125))
                        def hover_menu(index):
                            # PS/2 motion can be split into multiple packets.
                            # Observe the highlighted row before clicking.
                            row_y = 219 + index * 24 + 1
                            for attempt in range(32):
                                if sample(10, row_y) == (36, 85, 116):
                                    return
                                move(0, -8)
                            raise AssertionError(f"Could not hover launcher row {index}")
                        hover_menu(4)
                        click()
                        wait_for(b"AETHER TERMINAL READY", 4)
                        chord("ctrl", "d")
                        wait_for(b"AETHER TERMINAL CLOSED", 4)
                        move(0, 100)
                        click()
                        hover_menu(5)
                        click()
                        wait_for(b"AETHER ARCADE READY", 2)
                        key("q")
                        wait_for(b"AETHER ARCADE CLOSED", 2)
                        move(0, 100)
                        click()
                        hover_menu(3)
                        click()
                        wait_for(b"AETHER BROWSER READY", 3)
                        key("q")
                        wait_for(b"AETHER BROWSER CLOSED", 3)
                        move(0, 100)
                        click()
                        hover_menu(1)
                        click()
                        wait_for(b"AETHER SETTINGS READY", 4)
                        wait_for(b"AETHER SETTINGS STORAGE READY")
                        key("f1")
                        wait_for(b"AETHER FILE MANAGER READY", 4)
                        move(70, 100)
                        for _ in range(5):
                            move(0, 20)
                        move(0, -12)
                        click()
                        wait_color(200, 376, (36, 85, 116))
                        wait_color(315, 376, (26, 53, 73))
                        save_capture("aether-taskbar-windows")
                        # Clicking the focused task minimizes it and restores focus
                        # to the next visible window. Clicking again restores it.
                        click()
                        wait_color(200, 376, (21, 42, 59))
                        wait_color(315, 376, (36, 85, 116))
                        wait_color(45, 42, (40, 90, 156))
                        save_capture("aether-taskbar-minimized")
                        click()
                        wait_color(200, 376, (36, 85, 116))
                        wait_color(115, 82, (40, 90, 156))
                        # The title-bar control also minimizes the window.
                        for dx, dy in ((98, -100), (0, -100), (0, -94)):
                            move(dx, dy)
                        click()
                        wait_color(200, 376, (21, 42, 59))
                        wait_color(45, 42, (40, 90, 156))
                        for dx, dy in ((-98, 100), (0, 100), (0, 94)):
                            move(dx, dy)
                        click()
                        wait_color(200, 376, (36, 85, 116))
                        # Close Settings through its title-bar control.
                        for dx, dy in ((114, -100), (0, -100), (0, -94)):
                            move(dx, dy)
                        click()
                        wait_for(b"AETHER SETTINGS CLOSED", 4)
                        wait_color(45, 42, (40, 90, 156))
                        key("q")
                        wait_for(b"AETHER FILE MANAGER CLOSED", 4)
                        # Unsaved editor content requires confirmation before closing.
                        key("f3")
                        wait_for(b"AETHER EDITOR READY", 3)
                        key("a")
                        time.sleep(0.3)
                        # Editor frame begins at (80, 60), close button near (194, 70).
                        for dx, dy in ((-30, -21), (0, 0)):
                            move(dx, dy)
                        click()
                        wait_for(b"AETHER EDITOR CLOSE CONFIRMATION REQUIRED")
                        key("q")
                        wait_for(b"AETHER EDITOR CLOSED", 3)
                        # Maximize Files, verify the expanded content, then restore
                        # its original frame using the same title-bar control.
                        key("f1")
                        wait_for(b"AETHER FILE MANAGER READY", 5)
                        move(100, -20)
                        click()
                        wait_color(500, 250, (16, 25, 35))
                        wait_color(10, 2, (40, 90, 156))
                        save_capture("aether-files-maximized")
                        for dx, dy in ((100, -40), (100, 0), (100, 0), (4, 0)):
                            move(dx, dy)
                        click()
                        wait_color(45, 42, (40, 90, 156))
                        from desktop_reference import wallpaper_pixel
                        wait_color(500, 250, wallpaper_pixel(500, 250))
                        key("q")
                        wait_for(b"AETHER FILE MANAGER CLOSED", 5)
                        # An editor uses the expanded viewport and retains edits
                        # when restored to its original size.
                        key("f3")
                        wait_for(b"AETHER EDITOR READY", 4)
                        for dx, dy in ((-100, 60), (-100, 0), (-100, 0), (-100, 0), (-36, 0)):
                            move(dx, dy)
                        click()
                        wait_color(500, 360, (32, 52, 77))
                        key("a")
                        time.sleep(0.3)
                        for dx, dy in ((100, -60), (100, 0), (100, 0), (100, 0), (36, 0)):
                            move(dx, dy)
                        click()
                        wait_color(85, 62, (40, 90, 156))
                        for dx, dy in ((-100, 60), (-100, 0), (-100, 0), (-100, 0), (-4, 0)):
                            move(dx, dy)
                        click()
                        wait_for(b"AETHER EDITOR CLOSE CONFIRMATION REQUIRED", 2)
                        key("q")
                        wait_for(b"AETHER EDITOR CLOSED", 4)
                        key("f2")
                        wait_for(b"AETHER SETTINGS READY", 5)
                        move(0, 20)
                        click()
                        wait_color(500, 360, (32, 52, 77))
                        for dx, dy in ((100, -80), (100, 0), (100, 0), (100, 0), (4, 0)):
                            move(dx, dy)
                        click()
                        wait_color(115, 82, (40, 90, 156))
                        key("q")
                        wait_for(b"AETHER SETTINGS CLOSED", 5)
                        # Verify that init delegates system control to the
                        # graphical terminal and the selected command reaches
                        # the ACPI reset or S5 path. QEMU stays alive because
                        # this integration test uses -no-shutdown.
                        key("f5")
                        wait_for(b"AETHER TERMINAL READY", 4)
                        type_text(args.power_command)
                        key("ret")
                        deadline = time.monotonic() + 8
                        status = None
                        while time.monotonic() < deadline:
                            status = action("query-status", {})
                            if status.get("status") == "shutdown":
                                break
                            time.sleep(0.1)
                        if not status or status.get("status") != "shutdown":
                            data = serial.read_bytes() if serial.exists() else b""
                            raise AssertionError(
                                f"graphical terminal {args.power_command} did not reach "
                                "QEMU shutdown: "
                                f"status={status!r}, serial={data[-2000:]!r}")
                source = "GPT system disk" if args.system_disk else "development volume"
                firmware = "BIOS" if args.bios else "UEFI"
                print(f"{firmware}: icon hover, launches, taskbar, window controls and "
                      f"terminal ACPI {args.power_command} verified from the {source}")
            finally:
                process.terminate()
                try:
                    process.wait(timeout=3)
                except subprocess.TimeoutExpired:
                    process.kill()
                    process.wait()


if __name__ == "__main__":
    main()
