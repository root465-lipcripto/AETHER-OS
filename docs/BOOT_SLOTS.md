# Signed UEFI boot slots

The optional provisioned UEFI loader verifies a signed kernel package before
loading it. It supports a confirmed slot and a trial slot with three attempts.
The default development loader and BIOS images retain their existing behavior.
This feature does not enable UEFI Secure Boot on the machine.

The firmware loader-signature gate has a separate QEMU test. It creates an
ephemeral X.509 certificate, adds its public certificate to a disposable OVMF
`db`, enables Secure Boot, signs a copy of `BOOTX64.EFI`, and boots two
separate copies of the same ESP. OVMF must start the signed copy and report
`Access Denied` for the unsigned copy. The key and modified variable stores
are test-only and are removed when the test exits. This verifies firmware
image enforcement in OVMF; it does not sign release images, provision a
physical machine, or establish physical-firmware compatibility.

## Boot sequence

The loader reads `AETHER/BOOT0.CTL` and `AETHER/BOOT1.CTL` from its own
EFI System Partition. It selects the valid record with the highest generation.
Equal generations must contain identical records. A record contains the
confirmed slot and sequence, the optional trial slot and sequence, and the
remaining attempts.

The loader verifies the confirmed package and the trial signature, target,
sequence, payload digest and kernel image header. It decrements the attempt
count in the other record, calls the UEFI file flush operation, and reopens
the record for comparison before entering the trial kernel. A failed write
selects the confirmed kernel. A rejected or exhausted trial is abandoned
when the confirmed package is usable. If the confirmed package is invalid,
a valid trial may boot only after its attempt decrement is persisted. If no
trial can be used or that write fails, the loader stops and requires external
recovery. It never enters the damaged confirmed package.

The two records are each 72 bytes. The first 40 bytes hold the
`AETHBST1` marker, three little-endian 64-bit values for generation,
confirmed sequence and trial sequence, three bytes for confirmed slot,
trial slot and attempts, and five zero bytes. The final 32 bytes are the
SHA-256 of the first 40 bytes. Slot numbers are 0 and 1. A missing trial
uses slot 255 and zero sequence and attempts. Generation zero is invalid.

The UEFI file protocol defines the flush operation in the
[UEFI media access specification](https://uefi.org/specs/UEFI/2.10/13_Protocols_Media_Access.html#efi-file-protocol-flush).
Readback and redundant records cover the tested failure cases. Physical
power-loss behavior remains unverified.

## Provision a development image

Use a public RSA-2048 key with exponent 65537 and keep the signing private
key outside the image and source tree. The following commands assume
`PUBLIC` and `PRIVATE` point to an existing key pair. Use absolute paths.

```sh
export AETHER_BUILD_DIR="$PWD/build/provisioned-uefi"
export AETHER_BOOT_PUBLIC_KEY="$PUBLIC"
./scripts/build-uefi.sh
python3 tools/update_package.py pack --private-key "$PRIVATE" \
  --sequence 1 --kind kernel --target kernel \
  --payload "$AETHER_BUILD_DIR/kernel.bin" --output build/kernel-1.pkg
python3 tools/boot_slots.py --directory build/provisioned-slots \
  init --public-key "$PUBLIC" build/kernel-1.pkg
for name in SLOTA.PKG BOOT0.CTL BOOT1.CTL; do
  mcopy -i "$AETHER_BUILD_DIR/AETHER-UEFI.img" "build/provisioned-slots/$name" "::/AETHER/$name"
done
```

The public key is compiled into the EFI application. The build also produces
an ordinary unsigned BIOS image. The provisioned UEFI loader ignores the
development `KERNEL.BIN` file. Use a disposable image for initial testing.

## Build a Secure Boot UEFI image

`make secureboot-uefi-image` builds an ESP containing a kernel package in the
confirmed slot and signs `BOOTX64.EFI` for UEFI Secure Boot. Supply four
operator-owned PEM files through the environment:

```sh
export AETHER_BOOT_PUBLIC_KEY=/secure/path/kernel-update-public.pem
export AETHER_UPDATE_PRIVATE_KEY=/secure/path/kernel-update-private.pem
export AETHER_SECUREBOOT_SIGNING_KEY=/secure/path/uefi-loader-private.pem
export AETHER_SECUREBOOT_CERT=/secure/path/uefi-loader-cert.pem
make secureboot-uefi-image
```

The update private key must match the public key embedded in the loader. The
UEFI signing key must match its X.509 certificate, and that certificate must
be enrolled in the target firmware's `db` before it will accept the image.
The default artifacts are `build/AETHER-UEFI-secureboot.img` and its JSON
manifest. The builder verifies the EFI signature, checks loader and kernel
slot readback, and records SHA-256 digests. It never writes private keys into
the ESP or repository. It does not configure PK/KEK/db on a physical machine.

## Stage and confirm

With the system stopped and the target ESP mounted offline, stage a newer
signed kernel package using the ESP's AETHER directory.

```sh
python3 tools/boot_slots.py --directory /mnt/esp/AETHER \
  stage --public-key "$PUBLIC" build/kernel-2.pkg
python3 tools/boot_slots.py --directory /mnt/esp/AETHER inspect
```

To promote the candidate previously staged in a stopped system's AFS image,
use `stage-afs` and point it at that AFS image while `--directory` still points
to the offline ESP's `AETHER` directory:

```sh
python3 tools/boot_slots.py --directory /mnt/esp/AETHER \
  stage-afs --public-key "$PUBLIC" build/system-afs.raw
```

This host-side command validates the complete AFS image, reads `candidate.pkg`
and any `candidate.0` through `candidate.5` chunks, checks the descriptor hash,
then verifies the signed kernel package against the confirmed sequence before
writing the inactive ESP slot. The AFS image is only read. An incomplete,
corrupt, unsigned, non-kernel, malformed or rolled-back candidate is rejected
before either boot record or slot is changed. Keep the guest stopped and use
disposable images until the full process has been validated for the target.

The tool verifies the package and kernel header, writes the inactive slot,
checks its readback, then publishes the alternate record. Boot the image.
After the trial kernel completes its boot initialization and self-tests, it
writes a generation-, slot- and sequence-bound health record through UEFI
Runtime Services. On the next boot, the loader validates that record, commits
the trial as confirmed to the alternate control record, verifies the readback,
and removes the EFI variable. The host `confirm` command remains available for
offline operator confirmation.

```sh
python3 tools/boot_slots.py --directory /mnt/esp/AETHER \
  confirm --public-key "$PUBLIC" --sequence 2 --healthy
```

Never modify the ESP while the guest is running. Automatic acknowledgement
requires the firmware's Runtime Services code and data to fit in AETHER's
current identity-mapped 0–512 GiB range. If the kernel cannot validate that
mapping or `SetVariable` fails, the trial remains unconfirmed and its normal
attempt limit and fallback apply.

## Trust and remaining work

The embedded key verifies kernel packages only when this loader itself is
trusted. An attacker able to replace the EFI application can replace the
key. Firmware enforcement of a signed loader and independently provisioned
trust anchors remain necessary for a trusted boot chain. The checksummed
records detect accidental damage and torn writes. They do not authenticate
state or prevent deliberate disk replay. A trusted monotonic store is needed
for adversarial rollback protection.

The health variable and the on-disk boot records are not authenticated against
a malicious kernel or firmware. Firmware enforcement of the loader and a
trusted monotonic store are still needed for adversarial rollback protection.
BIOS still boots its embedded development kernel. Signed BIOS loading, key
rotation and revocation, and recovery media for two invalid records remain
open.

## Verification

`make boot-state-test` checks native and host record interoperability,
transition bounds, conflicting generations, torn records and kernel
preflight validation. `make secure-uefi-test` builds an isolated loader with
an ephemeral key, stages a trial through the AFS candidate bridge, and boots it
under OVMF/QEMU. It exercises confirmed and
trial boots, read-only media, automatic confirmation across restart, rejection
of an acknowledgement for a different trial generation, offline operator
confirmation, attempt exhaustion, corrupt and malformed signed packages,
recovery from a damaged confirmed slot using a valid trial, and damaged
records. Test private keys are held in memory and are not installed in the
image.

`make firmware-secureboot-qemu-test` builds a full provisioned UEFI test
image with ephemeral kernel-update and firmware-signing keys. It verifies the
signed loader and initial kernel package, runs the image under OVMF Secure
Boot, then replaces only the loader with the default unsigned development
loader and requires firmware rejection. It needs QEMU with Secure Boot OVMF
code and variable templates, OpenSSL, `mtools`, `sbsigntools`, and
`virt-fw-vars`. Set `AETHER_QEMU`, `AETHER_OVMF_SECURE_CODE`,
`AETHER_OVMF_SECURE_VARS`, `AETHER_SBSIGN`, `AETHER_SBVERIFY`, and
`AETHER_VIRT_FW_VARS` when tools are outside `PATH` or OVMF is outside its
standard location. Python dependencies for `virt-fw-vars` can be supplied
through `PYTHONPATH`.
