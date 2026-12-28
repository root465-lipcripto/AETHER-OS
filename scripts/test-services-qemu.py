#!/usr/bin/env python3
from __future__ import annotations

import os
from pathlib import Path
import shutil
import socket
import struct
import subprocess
import sys
import tempfile
import time

ROOT = Path(__file__).resolve().parent.parent
sys.path.insert(0, str(ROOT / "tools"))
import afs  # noqa: E402


def read_file(image: Path, name: bytes) -> bytes:
    afs.inspect_image(image)
    layout = afs.layout_for(image.stat().st_size)
    with image.open("rb") as f:
        directory = afs.read_block(f, layout["root_dir_block"])
        count = struct.unpack_from("<I", directory, 8)[0]
        for i in range(2, count):
            offset = afs.DIR_HEADER_SIZE + i * afs.DIR_ENTRY_SIZE
            inode, _, size = struct.unpack_from("<IBB", directory, offset)
            if directory[offset + 8:offset + 8 + size] != name:
                continue
            f.seek(layout["inode_start"] * afs.BLOCK_SIZE + (inode - 1) * afs.INODE_SIZE)
            data = f.read(afs.INODE_SIZE)
            length, _, start = struct.unpack_from("<QQQ", data, 32)
            f.seek(start * afs.BLOCK_SIZE)
            return f.read(length)
    raise AssertionError(f"missing file {name!r}")


def main() -> None:
    qemu = os.environ.get("AETHER_QEMU", "qemu-system-x86_64")
    with tempfile.TemporaryDirectory(prefix="services-", dir=ROOT / "build") as tmp:
        work = Path(tmp)
        supervisor, fixture = work / "supervisor.aex", work / "fixture.aex"
        for source, output, libraries in (
            ("userspace/service_supervisor.c", supervisor, ["userspace/service_config.c"]),
            ("tests/service_fixture.c", fixture, []),
        ):
            subprocess.run([str(ROOT / "scripts/build-aex-c.sh"), str(ROOT / source),
                str(output), output.stem, *(str(ROOT / lib) for lib in libraries)], check=True)
        obj, code, data, init = (work / n for n in ("init.o", "init.code", "init.data", "init.aex"))
        subprocess.run(["as", "--64", "-o", obj, ROOT / "examples/init.S"], check=True)
        for section, target in ((".text", code), (".data", data)):
            subprocess.run(["objcopy", "-O", "binary", f"--only-section={section}", obj, target], check=True)
        subprocess.run([sys.executable, ROOT / "tools/aex.py", "pack", init, "--code", code,
            "--data", data, "--bss-size", "0", "--stack-pages", "2"], check=True)
        (work / "services.cfg").write_text("supervisor\n")
        (work / "supervisor.cfg").write_text(
            "fail=fixture|on-failure|none|fail|alpha beta\n"
            "scoped=fixture|never|net|cap:ipv6-iid.key:read|scoped|alpha beta\n"
            "worker=fixture|never|none|worker|alpha beta\n"
            "pulse=fixture|always|net|pulse|alpha beta\n")
        (work / "ipv6-iid.key").write_bytes(bytes(32))
        (work / "neighbor.key").write_bytes(bytes(reversed(range(16))))
        image = work / "afs.raw"
        afs.format_image(image, 2 * 1024 * 1024)
        for name, source in (("init.aex", init), ("services.cfg", work / "services.cfg"),
                ("supervisor", supervisor), ("supervisor.cfg", work / "supervisor.cfg"),
                ("fixture", fixture), ("ipv6-iid.key", work / "ipv6-iid.key"),
                ("neighbor.key", work / "neighbor.key")):
            afs.put_file(image, name, source)

        def boot(exercise: bool, probe: bool = False, registry: bool = False,
                 invalid_acl: bool = False, firmware: str = "bios",
                 no_random: bool = False, cpu: str | None = None) -> bytes:
            path = work / "serial.sock"
            path.unlink(missing_ok=True)
            machine = "q35" if firmware == "uefi" else "pc"
            boot_image = ROOT / "build" / ("AETHER-UEFI.img" if firmware == "uefi" else "AETHER.img")
            command = [qemu, "-machine", machine, "-cpu",
                cpu or os.environ.get("AETHER_QEMU_CPU", "EPYC-v4"),
                "-m", "256M"]
            if firmware == "uefi":
                code = Path(os.environ.get("AETHER_OVMF_CODE", "/usr/share/edk2/ovmf/OVMF_CODE.fd"))
                variables = Path(os.environ.get("AETHER_OVMF_VARS", "/usr/share/edk2/ovmf/OVMF_VARS.fd"))
                if not code.is_file() or not variables.is_file():
                    raise RuntimeError("UEFI service test requires AETHER_OVMF_CODE and AETHER_OVMF_VARS")
                vars_copy = work / "OVMF_VARS.services.fd"
                shutil.copyfile(variables, vars_copy)
                command += ["-drive", f"if=pflash,unit=0,format=raw,readonly=on,file={code}",
                            "-drive", f"if=pflash,unit=1,format=raw,file={vars_copy}"]
            command += ["-drive", f"format=raw,file={boot_image},if=ide",
                "-drive", f"if=none,id=afs0,format=raw,file={image}", "-device",
                "virtio-blk-pci,drive=afs0,disable-modern=on", "-display", "none", "-chardev",
                f"socket,id=serial0,path={path},server=on,wait=on", "-serial", "chardev:serial0",
                "-monitor", "none", "-no-reboot", "-no-shutdown"]
            proc = subprocess.Popen(command, stdout=subprocess.DEVNULL, stderr=subprocess.PIPE)
            serial = None
            output = bytearray()
            try:
                deadline = time.monotonic() + 20
                while time.monotonic() < deadline and proc.poll() is None:
                    client = socket.socket(socket.AF_UNIX, socket.SOCK_STREAM)
                    try:
                        client.connect(str(path)); serial = client; break
                    except (FileNotFoundError, ConnectionRefusedError):
                        client.close(); time.sleep(0.05)
                if serial is None:
                    raise RuntimeError("could not connect to QEMU serial")
                def wait(marker: bytes, count: int = 1) -> None:
                    deadline = time.monotonic() + 45
                    while output.count(marker) < count:
                        if time.monotonic() >= deadline or proc.poll() is not None:
                            raise AssertionError(f"missing {marker!r} x{count}: {output[-2000:]!r}")
                        serial.settimeout(0.3)
                        try:
                            chunk = serial.recv(4096)
                        except TimeoutError:
                            continue
                        if not chunk: raise RuntimeError("QEMU serial closed")
                        output.extend(chunk)
                def send(line: bytes) -> None:
                    serial.sendall(line + b"\n")
                if invalid_acl:
                    wait(b"AETHER SERVICE ACL INVALID")
                    assert b"AETHER REGISTRY SERVER READY" not in output
                    return bytes(output)
                if probe:
                    wait(b"AETHER ARGUMENT PROBE PASSED")
                    return bytes(output)
                if no_random:
                    wait(b"AETHER SERVICE SUPERVISOR READY")
                    assert b"AETHER IID SECRET RANDOM SOURCE FAILED" not in output
                    assert b"AETHER IID SECRET READY" not in output
                    send(b"svc shutdown")
                    wait(b"AETHER SERVICE SUPERVISOR STOPPED")
                    return bytes(output)
                if registry:
                    wait(b"AETHER REGISTRY SERVER READY")
                    wait(b"AETHER REGISTRY CLIENT PASSED")
                    wait(b"AETHER REGISTRY SERVER REVOKED")
                    wait(b"AETHER REGISTRY HOLD CONNECTED")
                    send(b"svc restart server")
                    wait(b"AETHER REGISTRY SERVER READY", 2)
                    wait(b"AETHER REGISTRY HOLD RECONNECTED")
                    send(b"svc shutdown"); wait(b"AETHER SERVICE SUPERVISOR STOPPED")
                    return bytes(output)
                wait(b"AETHER SERVICE SUPERVISOR READY")
                wait(b"AETHER FIXTURE WORKER")
                wait(b"AETHER FIXTURE SCOPED CAP PASSED")
                wait(b"fail exited 7")
                if exercise:
                    wait(b"AETHER FIXTURE FAILURE", 2)
                    wait(b"AETHER FIXTURE PULSE", 2)
                    send(b"svc status"); wait(b"AETHER SERVICE STATUS END")
                    send(b"svc stop fail"); wait(b"fail stopped")
                    send(b"svc stop pulse"); wait(b"pulse stopped")
                    send(b"svc stop worker"); wait(b"worker stopped")
                    send(b'svc start "worker"'); wait(b"AETHER FIXTURE WORKER", 2)
                    send(b"svc restart 'worker'"); wait(b"AETHER FIXTURE WORKER", 3)
                    send(b"svc restart w\\orker"); wait(b"AETHER FIXTURE WORKER", 4)
                    send(b"svc start worker extra"); wait(b"service request failed")
                    send(b'svc restart "worker'); wait(b"service request failed", 2)
                else:
                    wait(b"fail retry-limit 7")
                    wait(b"pulse retry-limit 0")
                    send(b"svc status"); wait(b"AETHER SERVICE STATUS fail failed")
                    assert output.count(b"AETHER FIXTURE SCOPED CAP PASSED") == 1
                send(b"svc shutdown"); wait(b"AETHER SERVICE SUPERVISOR STOPPED")
                send(b"reap"); wait(b"reaped exited children")
                if exercise:
                    send(b"svc boot"); wait(b"AETHER SERVICE SUPERVISOR READY", 2)
                    send(b"svc shutdown"); wait(b"AETHER SERVICE SUPERVISOR STOPPED", 2)
                    send(b"reap"); wait(b"reaped exited children", 2)
                return bytes(output)
            finally:
                if serial: serial.close()
                if proc.poll() is None:
                    proc.terminate()
                    try: proc.wait(timeout=3)
                    except subprocess.TimeoutExpired: proc.kill(); proc.wait()
                if proc.stderr: proc.stderr.close()

        boot(True)
        first = read_file(image, b"supervisor.log")
        first_secret = read_file(image, b"ipv6-iid.key")
        assert len(first_secret) == 32 and any(first_secret), "supervisor did not provision the IID secret"
        assert b"fail exited 7" in first and b"worker stopped" in first
        boot(False)
        second = read_file(image, b"supervisor.log")
        second_secret = read_file(image, b"ipv6-iid.key")
        assert second_secret == first_secret, "IID secret changed across restart"
        assert second.startswith(first) and len(second) > len(first), "log did not survive reboot"
        if os.environ.get("AETHER_SERVICE_UEFI") == "1":
            output = boot(False, firmware="uefi")
            assert b"AETHER FIXTURE SCOPED CAP PASSED" in output
            assert read_file(image, b"ipv6-iid.key") == first_secret
        probe, child = work / "probe.aex", work / "argchild.aex"
        for source, output in (("tests/task_args_probe.c", probe), ("tests/task_args_child.c", child)):
            subprocess.run([str(ROOT / "scripts/build-aex-c.sh"), str(ROOT / source),
                            str(output), output.stem], check=True)
        image = work / "probe.raw"
        afs.format_image(image, 2 * 1024 * 1024)
        for name, source in (("init.aex", init), ("services.cfg", work / "services.cfg"),
                             ("supervisor", probe), ("argchild", child)):
            afs.put_file(image, name, source)
        boot(True, probe=True)
        registry = work / "registry.aex"
        subprocess.run([str(ROOT / "scripts/build-aex-c.sh"), str(ROOT / "tests/registry_fixture.c"),
                        str(registry), "registry"], check=True)
        (work / "supervisor.cfg").write_text("server=registry|never|none|server\n"
            "client=registry|never|none|client\nhold=registry|never|none|hold\n")
        (work / "supervisor.acl").write_text("client|server\nhold|server\n")
        image = work / "registry.raw"
        afs.format_image(image, 2 * 1024 * 1024)
        for name, source in (("init.aex", init), ("services.cfg", work / "services.cfg"),
                ("supervisor", supervisor), ("supervisor.cfg", work / "supervisor.cfg"),
                ("supervisor.acl", work / "supervisor.acl"), ("registry", registry)):
            afs.put_file(image, name, source)
        boot(True, registry=True)
        lifecycle = read_file(image, b"supervisor.log")
        assert b"client connected" in lifecycle and b"hold connected" in lifecycle
        assert b"disconnected" in lifecycle
        (work / "supervisor.acl").write_text("client|missing\n")
        image = work / "invalid-acl.raw"
        afs.format_image(image, 2 * 1024 * 1024)
        for name, source in (("init.aex", init), ("services.cfg", work / "services.cfg"),
                ("supervisor", supervisor), ("supervisor.cfg", work / "supervisor.cfg"),
                ("supervisor.acl", work / "supervisor.acl"), ("registry", registry)):
            afs.put_file(image, name, source)
        boot(False, invalid_acl=True)
        (work / "supervisor.cfg").write_text("")
        image = work / "no-rdrand.raw"
        afs.format_image(image, 2 * 1024 * 1024)
        for name, source in (("init.aex", init), ("services.cfg", work / "services.cfg"),
                ("supervisor", supervisor), ("supervisor.cfg", work / "supervisor.cfg"),
                ("ipv6-iid.key", work / "ipv6-iid.key")):
            afs.put_file(image, name, source)
        output = boot(False, no_random=True, cpu="qemu64")
        assert bytes(32) == read_file(image, b"ipv6-iid.key")
        assert b"AETHER USER COMPOSITOR SERVICE READY" not in output
        print("Service arguments, permissions, restart, registry, revocation and persistence passed in QEMU")


if __name__ == "__main__":
    main()
