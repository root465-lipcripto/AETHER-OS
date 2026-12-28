#!/usr/bin/env python3
"""Verify block and network reset after an injected unobserved completion."""
import os
from pathlib import Path
import selectors
import shutil
import subprocess
import tempfile
import time

ROOT = Path(__file__).resolve().parents[1]
BUILD = ROOT / "build" / "virtio-recovery"


def run_guest(command, marker):
    with subprocess.Popen(command, stdout=subprocess.PIPE, stderr=subprocess.STDOUT) as proc:
        output = bytearray()
        try:
            with selectors.DefaultSelector() as selector:
                selector.register(proc.stdout, selectors.EVENT_READ)
                deadline = time.monotonic() + 40
                while time.monotonic() < deadline:
                    for key, _ in selector.select(1):
                        part = os.read(key.fd, 4096)
                        if not part:
                            raise RuntimeError(f"QEMU exited: {output[-3000:]!r}")
                        output.extend(part)
                    if b"RECOVERY FAILED" in output:
                        raise AssertionError(output[-3000:])
                    if marker in output:
                        return
                raise TimeoutError(f"Recovery marker missing: {output[-3000:]!r}")
        finally:
            proc.terminate()
            try:
                proc.wait(timeout=3)
            except subprocess.TimeoutExpired:
                proc.kill()
                proc.wait()


def guest_command(firmware, interface, build, work):
    qemu = os.environ.get("AETHER_QEMU", "qemu-system-x86_64")
    code = os.environ.get("AETHER_OVMF_CODE", "/usr/share/edk2/ovmf/OVMF_CODE.fd")
    variables = os.environ.get("AETHER_OVMF_VARS", "/usr/share/edk2/ovmf/OVMF_VARS.fd")
    command = [qemu, "-machine", "pc" if firmware == "bios" else "q35",
               "-cpu", os.environ.get("AETHER_QEMU_CPU", "qemu64"),
               "-m", "256M", "-display", "none", "-serial", "stdio",
               "-monitor", "none", "-no-reboot", "-no-shutdown"]
    if firmware == "bios":
        command += ["-drive", f"format=raw,file={build/'AETHER.img'},if=ide"]
    else:
        var = work / f"{interface}-vars.fd"
        shutil.copyfile(variables, var)
        command += ["-drive", f"if=pflash,unit=0,format=raw,readonly=on,file={code}",
                    "-drive", f"if=pflash,unit=1,format=raw,file={var}",
                    "-drive", f"format=raw,snapshot=on,file={build/'AETHER-UEFI.img'},if=ide"]
    return command


def main():
    env = dict(os.environ, AETHER_TEST_VIRTIO_BLK="2", AETHER_BUILD_DIR=str(BUILD))
    subprocess.run([ROOT / "scripts/build-uefi.sh"], env=env, check=True,
                   stdout=subprocess.DEVNULL)
    with tempfile.TemporaryDirectory(dir=BUILD) as tmp:
        work = Path(tmp)
        for firmware in ("bios", "uefi"):
            for interface, option in (("legacy", "disable-modern=on"),
                                      ("transitional", "disable-legacy=off"),
                                      ("modern", "disable-legacy=on")):
                disk = work / f"{firmware}-{interface}.raw"
                data = bytearray(1024 * 1024)
                data[7*512:8*512] = bytes((i ^ 0xa5) & 255 for i in range(512))
                disk.write_bytes(data)
                command = guest_command(firmware, interface, BUILD, work)
                command += ["-drive", f"if=none,id=blk,format=raw,file={disk}",
                            "-device", f"virtio-blk-pci,drive=blk,{option}"]
                run_guest(command, b"AETHER VIRTIO BLOCK RECOVERY PASS")
                expected = bytes((i * 3 + (i // 512) * 29 + 7) & 255 for i in range(32 * 512))
                assert disk.read_bytes()[64*512:96*512] == expected
                print(f"{firmware}: {interface} reset, recovery and disk write passed", flush=True)
        net_build = BUILD / "net"
        env = dict(os.environ, AETHER_TEST_VIRTIO_NET="2", AETHER_BUILD_DIR=str(net_build))
        subprocess.run([ROOT / "scripts/build-uefi.sh"], env=env, check=True,
                       stdout=subprocess.DEVNULL)
        for firmware in ("bios", "uefi"):
            for interface, option in (("legacy", "disable-modern=on"),
                                      ("transitional", "disable-legacy=off"),
                                      ("modern", "disable-legacy=on")):
                command = guest_command(firmware, interface, net_build, work)
                command += ["-netdev", "user,id=net", "-device",
                            f"virtio-net-pci,netdev=net,{option}"]
                run_guest(command, b"AETHER VIRTIO NET RECOVERY PASS")
                print(f"{firmware}: {interface} network reset and transmission passed", flush=True)


if __name__ == "__main__":
    main()
