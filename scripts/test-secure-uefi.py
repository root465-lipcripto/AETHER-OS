#!/usr/bin/env python3
"""Exercise signed A/B kernel selection and durable attempts in OVMF."""
import os
import hashlib
from pathlib import Path
import re
import shutil
import subprocess
import sys
import tempfile
import time
import struct

from cryptography.hazmat.primitives import serialization
from cryptography.hazmat.primitives.asymmetric import rsa

ROOT = Path(__file__).resolve().parents[1]
sys.path.insert(0, str(ROOT / "tools"))
import boot_slots as slots
import afs
import update_package as package


def main():
    (ROOT / "build").mkdir(exist_ok=True)
    with tempfile.TemporaryDirectory(dir=ROOT / "build", prefix="secure-boot-") as temp:
        work = Path(temp)
        key = rsa.generate_private_key(public_exponent=65537, key_size=2048)
        public = work / "public.pem"
        public.write_bytes(key.public_key().public_bytes(serialization.Encoding.PEM,
                           serialization.PublicFormat.SubjectPublicKeyInfo))
        build = work / "build"
        env = dict(os.environ, AETHER_BUILD_DIR=str(build), AETHER_BOOT_PUBLIC_KEY=str(public))
        subprocess.run([ROOT / "scripts/build-uefi.sh"], env=env, check=True, stdout=subprocess.DEVNULL)
        payload = (build / "kernel.bin").read_bytes()
        alternate = work / "alternate"
        alternate_env = dict(os.environ, AETHER_BUILD_DIR=str(alternate),
                             AETHER_TEST_BIOS_PADDING="1", AETHER_TEST_BIOS_PADDING_BYTES="4096")
        subprocess.run([ROOT / "scripts/build.sh"], env=alternate_env, check=True, stdout=subprocess.DEVNULL)
        trial_payload = (alternate / "kernel.bin").read_bytes()
        assert (build / "kernel-layout.txt").read_text().split()[0] != \
               (alternate / "kernel-layout.txt").read_text().split()[0]
        initial = work / "initial.pkg"
        initial.write_bytes(package.pack(key, 41, "kernel", "kernel", payload))
        trial = work / "trial.pkg"
        trial.write_bytes(package.pack(key, 42, "kernel", "kernel", trial_payload))
        candidate_image = work / "candidate.afs"
        afs.format_image(candidate_image, 2 * 1024 * 1024)
        trial_data = trial.read_bytes()
        descriptor = b"AETHSTG1" + struct.pack("<Q", len(trial_data)) + hashlib.sha256(trial_data).digest()
        descriptor_path = work / "candidate-descriptor"
        descriptor_path.write_bytes(descriptor)
        afs.put_file(candidate_image, "candidate.pkg", descriptor_path)
        for index, offset in enumerate(range(0, len(trial_data), 65536)):
            chunk_path = work / f"candidate-chunk-{index}"
            chunk_path.write_bytes(trial_data[offset:offset + 65536])
            afs.put_file(candidate_image, f"candidate.{index}", chunk_path)
        directory = work / "slots"
        command = [sys.executable, ROOT / "tools/boot_slots.py", "--directory", directory]
        subprocess.run(command + ["init", "--public-key", public, initial], check=True, stdout=subprocess.DEVNULL)
        disk = work / "esp.img"
        shutil.copyfile(build / "AETHER-UEFI.img", disk)

        def copy_to(name):
            subprocess.run(["mcopy", "-o", "-i", disk, directory / name, "::/AETHER/" + name], check=True)

        def copy_from(name):
            subprocess.run(["mcopy", "-o", "-i", disk, "::/AETHER/" + name, directory / name], check=True)

        for name in (slots.SLOTS[0], *slots.RECORDS):
            copy_to(name)

        def boot(expected, success=True, readonly=False, serial_expected=None,
                 runtime_expected=False, variables=None):
            if variables is None:
                variables = work / "vars.fd"
                shutil.copyfile(os.environ.get("AETHER_OVMF_VARS", "/usr/share/edk2/ovmf/OVMF_VARS.fd"), variables)
            elif not variables.exists():
                shutil.copyfile(os.environ.get("AETHER_OVMF_VARS", "/usr/share/edk2/ovmf/OVMF_VARS.fd"), variables)
            debug, serial = work / "debug.log", work / "serial.log"
            debug.unlink(missing_ok=True)
            serial.unlink(missing_ok=True)
            qemu = [os.environ.get("AETHER_QEMU", "qemu-system-x86_64"), "-machine", "q35",
                    "-cpu", os.environ.get("AETHER_QEMU_CPU", "EPYC-v4"), "-m", "256M",
                    "-display", "none", "-monitor", "none", "-serial", f"file:{serial}",
                    "-debugcon", f"file:{debug}", "-no-reboot", "-no-shutdown",
                    "-drive", "if=pflash,unit=0,format=raw,readonly=on,file=" +
                    os.environ.get("AETHER_OVMF_CODE", "/usr/share/edk2/ovmf/OVMF_CODE.fd"),
                    "-drive", f"if=pflash,unit=1,format=raw,file={variables}",
                    ]
            if readonly:
                qemu += ["-drive", f"format=raw,file={disk},if=none,id=esp,readonly=on",
                         "-device", "virtio-blk-pci,drive=esp"]
            else:
                qemu += ["-drive", f"format=raw,file={disk},if=ide"]
            with (work / "errors").open("wb") as errors:
                proc = subprocess.Popen(qemu, stdout=errors, stderr=errors)
                try:
                    deadline = time.monotonic() + 60
                    marker = expected.encode()
                    serial_markers = ([item.encode() for item in serial_expected]
                                      if isinstance(serial_expected, (tuple, list)) else
                                      [serial_expected.encode()] if serial_expected else [])
                    while time.monotonic() < deadline and proc.poll() is None:
                        d = debug.read_bytes() if debug.exists() else b""
                        s = serial.read_bytes() if serial.exists() else b""
                        serial_ok = all(item in s for item in serial_markers)
                        runtime_match = re.search(
                            rb"AETHER UEFI signed trial handoff .* runtime=0x([0-9a-f]{16})", s)
                        runtime_ok = not runtime_expected or (
                            runtime_match is not None and int(runtime_match.group(1), 16) != 0)
                        if marker in d and (not success or b"AETHER OS BOOT OK" in s) and \
                                serial_ok and runtime_ok:
                            return
                        time.sleep(0.1)
                    raise AssertionError(f"missing {expected}: exit={proc.poll()} debug={d[-2000:]!r} "
                                         f"serial={s[-1000:]!r} errors={(work / 'errors').read_bytes()[-1000:]!r}")
                finally:
                    proc.terminate()
                    try:
                        proc.wait(timeout=4)
                    except subprocess.TimeoutExpired:
                        proc.kill()
                        proc.wait()

        def refresh():
            for name in slots.RECORDS:
                copy_from(name)
            return slots.read_state(directory)[1]

        boot("AETHER signed confirmed boot")
        assert refresh().confirmed_sequence == 41
        subprocess.run(command + ["stage-afs", "--public-key", public, candidate_image],
                       check=True, stdout=subprocess.DEVNULL)
        for name in (slots.SLOTS[1], *slots.RECORDS):
            copy_to(name)
        boot("AETHER trial state write failed; using confirmed slot", readonly=True)
        assert refresh().attempts == slots.ATTEMPTS
        boot("AETHER signed trial boot",
             serial_expected=("AETHER UEFI signed trial handoff slot=1 sequence=42",
                              "AETHER UEFI signed trial health acknowledgement stored"),
             runtime_expected=True,
             variables=work / "trial-vars.fd")
        state = refresh()
        assert state.trial_sequence == 42 and state.attempts == 2
        # Re-publish the same trial at a newer generation while retaining the
        # old EFI acknowledgement. The loader must reject the stale record.
        current, state = slots.read_state(directory)
        slots.publish(directory, current, state.next())
        for name in slots.RECORDS:
            copy_to(name)
        boot("AETHER signed trial boot",
             serial_expected=("AETHER UEFI signed trial handoff slot=1 sequence=42",
                              "AETHER UEFI signed trial health acknowledgement stored"),
             runtime_expected=True,
             variables=work / "trial-vars.fd")
        state = refresh()
        assert state.confirmed_sequence == 41 and state.trial_sequence == 42
        assert state.attempts == 1
        boot("AETHER signed trial health acknowledged; state confirmed",
             variables=work / "trial-vars.fd")
        state = refresh()
        assert state.confirmed_sequence == 42 and state.trial_slot == slots.NONE
        for name in slots.RECORDS:
            copy_to(name)
        boot("AETHER signed confirmed boot")
        assert refresh().confirmed_sequence == 42

        # Publish sequence 43, then exhaust the trial without confirming it.
        third = work / "third.pkg"
        third.write_bytes(package.pack(key, 43, "kernel", "kernel", payload))
        subprocess.run(command + ["stage", "--public-key", public, third], check=True, stdout=subprocess.DEVNULL)
        for name in (slots.SLOTS[0], *slots.RECORDS):
            copy_to(name)
        for remaining in (2, 1, 0):
            boot("AETHER signed trial boot")
            assert refresh().attempts == remaining
        boot("AETHER trial abandoned; using confirmed slot")
        assert refresh().trial_slot == slots.NONE

        # A corrupt signed trial must never execute.
        subprocess.run(command + ["stage", "--public-key", public, third], check=True, stdout=subprocess.DEVNULL)
        damaged = bytearray((directory / slots.SLOTS[0]).read_bytes())
        damaged[100] ^= 1
        (directory / slots.SLOTS[0]).write_bytes(damaged)
        for name in (slots.SLOTS[0], *slots.RECORDS):
            copy_to(name)
        boot("AETHER trial abandoned; using confirmed slot")
        assert refresh().confirmed_sequence == 42

        # Even a correctly signed package must contain a valid kernel image.
        current, state = slots.read_state(directory)
        (directory / slots.SLOTS[0]).write_bytes(package.pack(key, 43, "kernel", "kernel", b"invalid kernel"))
        slots.publish(directory, current, state.next(trial_slot=0, trial_sequence=43, attempts=slots.ATTEMPTS))
        for name in (slots.SLOTS[0], *slots.RECORDS):
            copy_to(name)
        boot("AETHER trial abandoned; using confirmed slot")
        assert refresh().trial_slot == slots.NONE

        # A damaged confirmed package is never executed. With no valid trial,
        # the loader stops and leaves the operator to recover the ESP.
        confirmed = directory / slots.SLOTS[1]
        original = confirmed.read_bytes()
        damaged = bytearray(original)
        damaged[-1] ^= 1
        confirmed.write_bytes(damaged)
        copy_to(slots.SLOTS[1])
        boot("AETHER confirmed slot rejected; recovery trial unavailable", success=False)
        confirmed.write_bytes(original)
        copy_to(slots.SLOTS[1])

        # If the confirmed package is damaged but a newer signed trial is
        # valid, persist its attempt decrement before using it for recovery.
        current, state = slots.read_state(directory)
        recovery = work / "recovery.pkg"
        recovery.write_bytes(package.pack(key, 43, "kernel", "kernel", payload))
        subprocess.run(command + ["stage", "--public-key", public, recovery], check=True,
                       stdout=subprocess.DEVNULL)
        for name in (slots.SLOTS[0], *slots.RECORDS):
            copy_to(name)
        damaged = bytearray(original)
        damaged[-1] ^= 1
        confirmed.write_bytes(damaged)
        copy_to(slots.SLOTS[1])
        boot("AETHER recovery trial boot; confirmed slot rejected")
        assert refresh().attempts == slots.ATTEMPTS - 1
        confirmed.write_bytes(original)
        copy_to(slots.SLOTS[1])
        subprocess.run(command + ["confirm", "--public-key", public,
                                  "--sequence", "43", "--healthy"], check=True,
                       stdout=subprocess.DEVNULL)
        for name in slots.RECORDS:
            copy_to(name)

        # One torn record is recoverable. Two invalid records fail closed.
        current, state = slots.read_state(directory)
        (directory / slots.RECORDS[1-current]).write_bytes(bytes(72))
        copy_to(slots.RECORDS[1-current])
        boot("AETHER signed confirmed boot")
        (directory / slots.RECORDS[current]).write_bytes(bytes(72))
        copy_to(slots.RECORDS[current])
        boot("AETHER boot state invalid", success=False)
        print("UEFI: signed slots, durable attempts, stale-ack rejection, confirmation, fallback and torn records verified")


if __name__ == "__main__":
    main()
