#!/usr/bin/env python3
"""Boot an isolated desktop with imported PNG frames and verify its pixels."""
import importlib.util
import json
from pathlib import Path
import shutil
import socket
import subprocess
import sys
import tempfile
import time

from PIL import Image

ROOT = Path(__file__).resolve().parents[1]
sys.path[:0] = [str(ROOT / "tools"), str(ROOT / "scripts")]
import afs
from desktop_reference import wallpaper_pixel

spec = importlib.util.spec_from_file_location("icon_compiler", ROOT / "tools/build-desktop-icons.py")
compiler = importlib.util.module_from_spec(spec)
spec.loader.exec_module(compiler)
spec = importlib.util.spec_from_file_location("desktop_test", ROOT / "scripts/test-uefi-user-compositor.py")
desktop_test = importlib.util.module_from_spec(spec)
spec.loader.exec_module(desktop_test)


def main():
    with tempfile.TemporaryDirectory(dir=ROOT / "build", prefix="art-") as directory:
        work = Path(directory)
        shutil.copytree(ROOT / "userspace", work / "userspace")
        (work / "assets/desktop").mkdir(parents=True)
        for name in compiler.NAMES:
            shutil.copy(ROOT / "assets/desktop" / (name + ".txt"), work / "assets/desktop")
        first = Image.new("RGBA", (24, 20), (255, 0, 0, 128))
        second = Image.new("RGBA", (24, 20), (0, 255, 0, 255))
        first.save(work / "assets/desktop/files.png", save_all=True,
                   append_images=[second], duration=[1500, 1500], loop=0)
        (work / "userspace/include/desktop_icon_art.h").write_text(compiler.compile_atlas(work))
        subprocess.run([ROOT / "scripts/build-aex-c.sh",
                        work / "userspace/compositor_service.c", work / "compositor.aex",
                        "compositor"], check=True, stdout=subprocess.DEVNULL)
        subprocess.run(["as", "--64", "-o", work / "init.o", ROOT / "examples/init.S"], check=True)
        for section in ("text", "data"):
            subprocess.run(["objcopy", "-O", "binary", f"--only-section=.{section}",
                            work / "init.o", work / section], check=True)
        subprocess.run([sys.executable, ROOT / "tools/aex.py", "pack", work / "init.aex",
                        "--code", work / "text", "--data", work / "data",
                        "--bss-size", "0", "--stack-pages", "2"], check=True,
                       stdout=subprocess.DEVNULL)
        (work / "services.cfg").write_bytes(b"compositor\n")
        afs.format_image(work / "afs.raw", 1024 * 1024)
        for name in ("init.aex", "services.cfg", "compositor.aex"):
            afs.put_file(work / "afs.raw", name.removesuffix(".aex") if name == "compositor.aex" else name,
                         work / name)
        shutil.copyfile(desktop_test.OVMF_VARS, work / "vars.fd")
        qmp_path = work / "q"
        serial = work / "serial.log"
        command = [desktop_test.QEMU, "-machine", "q35", "-cpu", desktop_test.QEMU_CPU,
                   "-smp", "1", "-m", "256M", "-display", "none", "-monitor", "none",
                   "-serial", f"file:{serial}", "-qmp", f"unix:{qmp_path},server=on,wait=off",
                   "-drive", f"if=pflash,unit=0,format=raw,readonly=on,file={desktop_test.OVMF_CODE}",
                   "-drive", f"if=pflash,unit=1,format=raw,file={work / 'vars.fd'}",
                   "-drive", f"format=raw,snapshot=on,file={ROOT / 'build/AETHER-UEFI.img'},if=ide",
                   "-drive", f"if=none,id=afs0,format=raw,snapshot=on,file={work / 'afs.raw'}",
                   "-device", "virtio-blk-pci,drive=afs0,disable-modern=on",
                   "-no-reboot", "-no-shutdown"]
        with (work / "errors").open("wb") as errors:
            process = subprocess.Popen(command, stdout=errors, stderr=errors)
            try:
                deadline = time.monotonic() + 45
                while not serial.exists() or b"AETHER USER COMPOSITOR SERVICE READY" not in serial.read_bytes():
                    if process.poll() is not None or time.monotonic() >= deadline:
                        raise RuntimeError(f"desktop did not start, QEMU exit {process.poll()}: "
                                           f"{(work / 'errors').read_text(errors='replace')[-2000:]} "
                                           f"{serial.read_text(errors='replace')[-2000:] if serial.exists() else ''}")
                    time.sleep(0.1)
                with socket.socket(socket.AF_UNIX, socket.SOCK_STREAM) as sock:
                    sock.settimeout(10)
                    sock.connect(str(qmp_path))
                    with sock.makefile("rwb", buffering=0) as stream:
                        def response():
                            while True:
                                line = stream.readline()
                                if not line:
                                    raise RuntimeError("QMP closed")
                                value = json.loads(line)
                                if "event" not in value:
                                    return value

                        def action(name, arguments):
                            stream.write(json.dumps({"execute": name, "arguments": arguments}).encode() + b"\r\n")
                            reply = response()
                            if "return" not in reply:
                                raise RuntimeError(reply)

                        if "QMP" not in response():
                            raise RuntimeError("missing QMP greeting")
                        action("qmp_capabilities", {})

                        def sample():
                            shot = work / "screen.ppm"
                            shot.unlink(missing_ok=True)
                            action("human-monitor-command", {"command-line": f"screendump {shot}"})
                            data = shot.read_bytes()
                            header, offset = desktop_test.ppm_header(data)
                            return desktop_test.pixel(data, offset, 36, 36, int(header[1]), int(header[2]))

                        def wait_color(color):
                            end = time.monotonic() + 8
                            while time.monotonic() < end:
                                if sample() == color:
                                    return
                                time.sleep(0.05)
                            raise AssertionError(f"desktop pixel did not become {color}")

                        def move(dx, dy):
                            action("input-send-event", {"events": [
                                {"type": "rel", "data": {"axis": "x", "value": dx}},
                                {"type": "rel", "data": {"axis": "y", "value": dy}}]})
                            time.sleep(0.15)

                        background = wallpaper_pixel(36, 36)
                        resting = tuple((c * 127 + v * 128 + 127) // 255 for c, v in zip(background, (255, 0, 0)))
                        wait_color(resting)
                        for dx, dy in ((-100, -70), (-100, -70), (-96, -28)):
                            move(dx, dy)
                        wait_color((0, 255, 0))
                        move(100, 70)
                        wait_color(resting)
                        time.sleep(1.6)
                        if sample() != resting:
                            raise AssertionError("animation continued after pointer left")
                print("UEFI: imported PNG transparency, hover timing and resting frame verified")
            finally:
                process.terminate()
                try:
                    process.wait(timeout=3)
                except subprocess.TimeoutExpired:
                    process.kill()
                    process.wait()


if __name__ == "__main__":
    main()
