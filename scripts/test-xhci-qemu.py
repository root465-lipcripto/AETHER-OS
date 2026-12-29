#!/usr/bin/env python3
"""Probe xHCI capabilities and read root-port status without reconfiguration."""
import os
from pathlib import Path
import re
import selectors
import shutil
import subprocess
import tempfile
import time

ROOT = Path(__file__).resolve().parents[1]


def run(firmware: str, work: Path) -> None:
    qemu = os.environ.get("AETHER_QEMU", "qemu-system-x86_64")
    cpu = os.environ.get("AETHER_QEMU_CPU", "EPYC-v4")
    command = [qemu, "-machine", "pc" if firmware == "BIOS" else "q35",
               "-cpu", cpu, "-smp", "2", "-m", "256M", "-display", "none",
               "-serial", "stdio", "-monitor", "none", "-no-reboot", "-no-shutdown",
               "-device", "qemu-xhci,id=xhci", "-device", "usb-kbd,bus=xhci.0",
               "-device", "usb-mouse,bus=xhci.0"]
    if firmware == "UEFI":
        code = os.environ.get("AETHER_OVMF_CODE", "/usr/share/edk2/ovmf/OVMF_CODE.fd")
        variables = os.environ.get("AETHER_OVMF_VARS", "/usr/share/edk2/ovmf/OVMF_VARS.fd")
        dest = work / "vars.fd"
        shutil.copyfile(variables, dest)
        command += ["-drive", f"if=pflash,unit=0,format=raw,readonly=on,file={code}",
                    "-drive", f"if=pflash,unit=1,format=raw,file={dest}"]
    image = ROOT / "build" / ("AETHER.img" if firmware == "BIOS" else "AETHER-UEFI.img")
    command += ["-drive", f"format=raw,snapshot=on,file={image},if=ide"]
    process = subprocess.Popen(command, stdin=subprocess.DEVNULL, stdout=subprocess.PIPE,
                               stderr=subprocess.STDOUT)
    output = bytearray()
    try:
        with selectors.DefaultSelector() as selector:
            selector.register(process.stdout, selectors.EVENT_READ)
            deadline = time.monotonic() + 45
            while time.monotonic() < deadline and process.poll() is None:
                if not selector.select(0.5):
                    continue
                chunk = os.read(process.stdout.fileno(), 4096)
                if not chunk:
                    break
                output.extend(chunk)
                match = re.search(
                    rb"AETHER XHCI CAPABILITIES version=([0-9a-f]{4}) slots=(\d+) "
                    rb"ports=(\d+) interrupters=(\d+) bar=([0-9a-f]{16}) length=(\d+)\r?\n",
                    output)
                if match:
                    version, slots, ports, interrupters, base, length = match.groups()
                    assert int(version, 16) >= 0x0100
                    assert int(slots) > 0 and int(ports) >= 2 and int(interrupters) > 0
                    if int(base, 16) == 0 or int(length) < 0x1000:
                        raise AssertionError(
                            f"{firmware}: invalid xHCI BAR base={base.decode()} "
                            f"length={int(length)} output={output[-1200:]!r}")
                    assert (int(base, 16) >= 0x100000000) == (firmware == "UEFI")
                    assert b"id=1b36:000d class=0c:03" in output
                    if (b"AETHER XHCI INITIALIZED command-ring=256 "
                            b"event-ring=256 polling slot-command-test=PASS\r\n"
                            not in output):
                        continue
                    summary = re.search(rb"AETHER XHCI PORT SUMMARY connected=(\d+)\r?\n", output)
                    if not summary:
                        continue
                    if int(summary.group(1)) < 1:
                        raise AssertionError(
                            f"{firmware}: expected attached USB devices on a root port; "
                            f"output={output[-1800:]!r}")
                    descriptor = re.search(
                        rb"AETHER XHCI DEVICE DESCRIPTOR READ port=(\d+) slot=(\d+) "
                        rb"speed=(\d+) bytes=(8|18) ep0-max-packet=(8|64|512) "
                        rb"vid=([0-9a-f]{4}) pid=([0-9a-f]{4}) hid-stage=(\d+)\r?\n", output)
                    if not descriptor:
                        raise AssertionError(
                            f"{firmware}: connected USB device was not addressed and "
                            f"described; output={output[-2400:]!r}")
                    port, slot, speed, descriptor_bytes, packet, vendor, product, hid_stage = (
                        descriptor.groups())
                    assert int(hid_stage) == 4, (
                        f"{firmware}: HID endpoint/configuration stage={hid_stage}; "
                        f"output={output[-1600:]!r}")
                    assert 1 <= int(port) <= int(ports)
                    assert 1 <= int(slot) <= int(slots)
                    assert int(speed) in (1, 2, 3, 4)
                    assert int(packet) in (8, 64, 512)
                    assert int(vendor, 16) != 0 and int(product, 16) != 0
                    hid = re.search(
                        rb"AETHER XHCI BOOT HID interface=(\d+) protocol=(1|2) "
                        rb"endpoint=([0-9a-f]{2}) max-packet=(\d+) interval=(\d+) "
                        rb"configuration=(\d+)\r?\n", output)
                    if not hid:
                        raise AssertionError(
                            f"{firmware}: no valid boot-HID interface was selected; "
                            f"output={output[-2400:]!r}")
                    interface, protocol, endpoint, max_packet, interval, configuration = (
                        hid.groups())
                    assert 0 <= int(interface) <= 255
                    assert int(protocol) in (1, 2)
                    assert int(endpoint, 16) & 0x80
                    assert 0 < int(max_packet) <= 1024 and int(interval) > 0
                    assert int(configuration) > 0
                    assert b"AETHER OS BOOT OK" in output
                    print(f"{firmware}: xHCI v{version.decode()} slots={int(slots)} "
                          f"ports={int(ports)} interrupters={int(interrupters)} "
                          f"BAR={base.decode()} bytes={int(length)} "
                          f"connected-root-ports={int(summary.group(1))} "
                          f"USB port={int(port)} speed={int(speed)} "
                          f"descriptor-bytes={int(descriptor_bytes)} "
                          f"VID:PID={vendor.decode()}:{product.decode()} "
                          f"HID protocol={int(protocol)} ep={endpoint.decode()} "
                          f"max-packet={int(max_packet)} interval={int(interval)}")
                    return
                if b"; controller left untouched" in output:
                    break
        raise AssertionError(f"{firmware} xHCI capability probe failed: {output[-3000:]!r}")
    finally:
        if process.poll() is None:
            process.terminate()
            try:
                process.wait(timeout=3)
            except subprocess.TimeoutExpired:
                process.kill()
                process.wait()
        process.stdout.close()


if __name__ == "__main__":
    with tempfile.TemporaryDirectory(prefix="aether-xhci-", dir=ROOT / "build") as temp:
        for firmware in ("BIOS", "UEFI"):
            run(firmware, Path(temp))
