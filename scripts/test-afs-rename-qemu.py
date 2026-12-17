#!/usr/bin/env python3
"""Check rename permissions, contents and persistence on disposable AFS disks."""
import os
from pathlib import Path
import runpy
import selectors
import subprocess
import sys
import tempfile
import time

ROOT = Path(__file__).resolve().parents[1]
sys.path.insert(0, str(ROOT / "tools"))
import afs

guest_command = runpy.run_path(str(ROOT / "scripts/test-virtio-recovery.py"))["guest_command"]
read_file = runpy.run_path(str(ROOT / "scripts/test-storage-writes.py"))["read_file"]


def boot(work, disk, firmware, marker, build=None, failure=b"AETHER RENAME FAILED"):
    command = guest_command(firmware, "rename", build or ROOT / "build", work)
    command += ["-drive", f"if=none,id=afs,format=raw,file={disk}",
                "-device", "virtio-blk-pci,drive=afs,disable-legacy=on"]
    with subprocess.Popen(command, stdout=subprocess.PIPE, stderr=subprocess.STDOUT,
                          stdin=subprocess.DEVNULL) as process:
        output = bytearray()
        try:
            with selectors.DefaultSelector() as selector:
                selector.register(process.stdout, selectors.EVENT_READ)
                deadline = time.monotonic() + 60
                while time.monotonic() < deadline:
                    for key, _ in selector.select(1):
                        part = os.read(key.fd, 4096)
                        if not part:
                            raise RuntimeError(output[-4000:])
                        output.extend(part)
                    if failure in output and b"\n" in output[output.index(failure):]:
                        raise AssertionError(output[-4000:])
                    if marker in output:
                        return
                raise TimeoutError(output[-4000:])
        finally:
            process.terminate()
            try:
                process.wait(timeout=3)
            except subprocess.TimeoutExpired:
                process.kill()
                process.wait()


def shell_test(work, firmware):
    obj, code, data = (work / name for name in ("shell.o", "shell.code", "shell.data"))
    subprocess.run(["as", "--64", "-o", obj, ROOT / "examples/init.S"], check=True)
    for section, output in ((".text", code), (".data", data)):
        subprocess.run(["objcopy", "-O", "binary", f"--only-section={section}", obj, output], check=True)
    shell = work / f"shell-{firmware}.aex"
    subprocess.run([sys.executable, ROOT / "tools/aex.py", "pack", shell,
                    "--code", code, "--data", data, "--bss-size", "0", "--stack-pages", "2"],
                   check=True, stdout=subprocess.DEVNULL)
    disk = work / f"shell-{firmware}.raw"
    afs.format_image(disk, 1024 * 1024)
    afs.put_file(disk, "init.aex", shell)
    for name in ("source.txt", "occupied.txt"):
        afs.put_file(disk, name, work / "payload")
    command = guest_command(firmware, "rename-shell", ROOT / "build", work)
    command += ["-drive", f"if=none,id=afs,format=raw,file={disk}",
                "-device", "virtio-blk-pci,drive=afs,disable-legacy=on"]
    with subprocess.Popen(command, stdin=subprocess.PIPE, stdout=subprocess.PIPE,
                          stderr=subprocess.STDOUT) as process:
        output = bytearray()
        try:
            with selectors.DefaultSelector() as selector:
                selector.register(process.stdout, selectors.EVENT_READ)

                def expect(marker):
                    deadline = time.monotonic() + 45
                    while marker not in output and time.monotonic() < deadline:
                        for key, _ in selector.select(1):
                            part = os.read(key.fd, 4096)
                            if not part:
                                raise RuntimeError(output[-4000:])
                            output.extend(part)
                    if marker not in output:
                        raise TimeoutError(output[-4000:])
                    del output[:output.index(marker) + len(marker)]

                expect(b"aether> ")
                for line, response in (
                    (b"rename source.txt occupied.txt\n", b"rename failed"),
                    (b"rename source.txt moved.txt\n", b"file renamed"),
                    (b"cat moved.txt\n", b"payload"),
                    (b"rm moved.txt\n", b"file deleted"),
                    (b"rm moved.txt\n", b"delete failed"),
                    (b"mkdir docs\n", b"directory created"),
                    (b"mkdir docs/sub\n", b"directory created"),
                    (b"rename occupied.txt docs/sub/moved.txt\n", b"file renamed"),
                    (b"ls docs/sub\n", b"moved.txt"),
                    (b"cat docs/sub/moved.txt\n", b"payload"),
                    (b"rm docs/sub/moved.txt\n", b"file deleted"),
                    (b"rm docs/sub\n", b"file deleted"),
                    (b"rm docs\n", b"file deleted"),
                ):
                    process.stdin.write(line)
                    process.stdin.flush()
                    expect(response)
                    expect(b"aether> ")
        finally:
            process.terminate()
            try:
                process.wait(timeout=3)
            except subprocess.TimeoutExpired:
                process.kill()
                process.wait()
    afs.inspect_image(disk)
    try:
        read_file(disk, "moved.txt")
    except AssertionError:
        pass
    else:
        raise AssertionError("deleted shell file remains on disk")


def main():
    with tempfile.TemporaryDirectory(prefix="afs-rename-", dir=ROOT / "build") as tmp:
        work = Path(tmp)
        for source, output in (("afs_rename_init.c", "init"), ("afs_rename_denied.c", "deny")):
            subprocess.run([ROOT / "scripts/build-aex-c.sh", ROOT / "tests" / source,
                            work / (output + ".aex"), output],
                           check=True, stdout=subprocess.DEVNULL)
        payload = work / "payload"
        payload.write_bytes(b"payload")
        for firmware in ("bios", "uefi"):
            disk = work / (firmware + ".raw")
            afs.format_image(disk, 1024 * 1024)
            afs.put_file(disk, "init.aex", work / "init.aex")
            afs.put_file(disk, "deny.aex", work / "deny.aex")
            afs.put_file(disk, "source.txt", payload)
            afs.put_file(disk, "occupied.txt", payload)
            boot(work, disk, firmware, b"AETHER RENAME PASS")
            afs.inspect_image(disk)
            assert read_file(disk, "moved.txt") == b"payload"
            assert read_file(disk, "occupied.txt") == b"payload"
            boot(work, disk, firmware, b"AETHER RENAME PERSISTED")
            afs.inspect_image(disk)
            shell_test(work, firmware)
            print(f"{firmware}: rename, scoped permissions and remount passed", flush=True)


def fault_test():
    with tempfile.TemporaryDirectory(prefix="afs-rename-fault-", dir=ROOT / "build") as tmp:
        work = Path(tmp)
        payload = work / "payload"
        payload.write_bytes(b"payload")
        denied = work / "denied.c"
        denied.write_text('#define AETHER_RENAME_NO_ROUNDTRIP 1\n'
                          f'#include "{ROOT / "tests/afs_rename_denied.c"}"\n')
        subprocess.run([ROOT / "scripts/build-aex-c.sh", denied,
                        work / "deny.aex", "deny"], check=True, stdout=subprocess.DEVNULL)
        for phase in (3, 7):
            build = work / f"build-{phase}"
            subprocess.run([ROOT / "scripts/build-uefi.sh"], check=True, stdout=subprocess.DEVNULL,
                           env=dict(os.environ, AETHER_BUILD_DIR=str(build),
                                    AETHER_TEST_JOURNAL_FAIL=str(phase)))
            wrapper = work / f"fault-{phase}.c"
            wrapper.write_text(f'#define AETHER_RENAME_FAULT_PHASE {phase}\n'
                               f'#include "{ROOT / "tests/afs_rename_init.c"}"\n')
            init = work / f"init-{phase}.aex"
            subprocess.run([ROOT / "scripts/build-aex-c.sh", wrapper, init, "init"],
                           check=True, stdout=subprocess.DEVNULL)
            for firmware in ("bios", "uefi"):
                disk = work / f"{firmware}-{phase}.raw"
                afs.format_image(disk, 1024 * 1024)
                for name, source in (("init.aex", init), ("deny.aex", work / "deny.aex"),
                                     ("source.txt", payload), ("occupied.txt", payload)):
                    afs.put_file(disk, name, source)
                boot(work, disk, firmware, b"AETHER RENAME PASS", build)
                afs.inspect_image(disk)
                assert read_file(disk, "moved.txt") == b"payload"
                boot(work, disk, firmware, b"AETHER RENAME PERSISTED", build)
                print(f"{firmware}: rename journal fault at phase {phase} passed", flush=True)


if __name__ == "__main__":
    if sys.argv[1:] == ["--fault"]:
        fault_test()
    elif not sys.argv[1:]:
        main()
    else:
        raise SystemExit("usage: test-afs-rename-qemu.py [--fault]")
