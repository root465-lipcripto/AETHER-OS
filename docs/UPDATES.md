# Signed update packages

AETHER can verify signed packages in Ring 3 and explicitly stage a verified
package in AFS. Staging writes only candidate files. It does not change
the running kernel, boot files, installed applications, or boot selection.
Automatic installation and boot rollback are still unimplemented.

## Package format

The package is a 96-byte header, a 256-byte RSA signature, and exactly the
declared payload bytes. All integers in the header are little-endian.

| Offset | Size | Field |
| --- | ---: | --- |
| 0 | 8 | ASCII `AETHUPD1` |
| 8 | 4 | Format version, 1 |
| 12 | 4 | Architecture, 1 for x86-64 |
| 16 | 8 | Nonzero release sequence |
| 24 | 8 | Payload size, 1 through 16 MiB |
| 32 | 4 | Artifact kind, 1 for kernel or 2 for AEX |
| 36 | 4 | Reserved, zero |
| 40 | 24 | NUL-terminated target identifier, zero-padded |
| 64 | 32 | SHA-256 of the payload |

Targets contain only lowercase ASCII letters, digits, hyphens, and
underscores. The kernel target must be `kernel`. The signature covers
the complete header using RSA-PSS, a 2048-bit key, exponent 65537,
SHA-256, MGF1-SHA-256, and a 32-byte salt. The native verifier checks the
signature before accepting payload chunks and requires a sequence
strictly greater than the supplied installed sequence. It rejects
truncation, excess bytes, and a mismatched payload digest.

## Build and use

The host tools require Python's `cryptography` package. Keep the signing
private key outside the source tree and distribute only its public key
to verifier builds. The following commands use example file names and
an existing key pair.

```sh
python3 tools/update_package.py pack --private-key signing-private.pem \
  --sequence 42 --kind aex --target editor --payload editor.aex \
  --output update.pkg
python3 tools/update_package.py verify --public-key signing-public.pem \
  --installed-sequence 41 update.pkg
python3 scripts/build-update-check.py --public-key signing-public.pem \
  --installed-sequence 41 --output update-check.aex
python3 scripts/build-update-check.py --public-key signing-public.pem \
  --installed-sequence 41 --stage --output update-stage.aex
python3 scripts/build-update-check.py --public-key signing-public.pem \
  --installed-sequence 41 --candidate --output candidate-check.aex
```

Install the provisioned AEX files in the development AFS root as
`update-check`, `update-stage` and `candidate-check`, and the package
as `update.pkg`. The shell command `start-read update-check` verifies the
package without writing. The explicit `stage-update` command grants
read access to `update.pkg` and read/write access to `candidate.pkg`
and `candidate.0` through `candidate.5` only. Run
`start-read candidate-check` to verify a staged package independently.

Packages up to 65,536 bytes are stored directly in `candidate.pkg`.
Larger packages, up to 393,216 bytes including the header and signature,
are split into at most six 65,536-byte files. For these packages
`candidate.pkg` contains a 48-byte descriptor with the eight-byte
`AETHSTG1` marker, the little-endian 64-bit package length, and the SHA-256
of the complete package. The candidate verifier checks the descriptor,
chunk lengths and digest, then verifies the signed package.

The staging agent verifies the complete package in memory before writing.
For a chunked package it first replaces the descriptor with the invalid
`AETHBAD1` marker, writes and reads back each chunk, then publishes and
reads back the descriptor. A rejected input leaves the previous candidate
untouched. A failure after invalidation leaves the new candidate unavailable.
Each replacement uses the journaled AFS write path. This ordering has not
been tested under physical power loss.

The installed sequence and public key are build-time inputs for this
initial verifier. The default desktop image contains no provisioned
signing key or update agent. A build-time sequence is not a persistent
anti-rollback counter. The current firmware loader checks kernel
integrity with a noncryptographic checksum, and writable AFS can contain
a replaced verifier. This implementation therefore does not establish
a trusted boot chain or protect against an attacker who can rewrite the
disk. Do not activate staged packages using the current shell.

## Recovery and activation design

The next implementation must provide a trusted boot verifier and
independently provisioned trust anchors, plus two bootable slots and
a recovery path. Each slot must be verified against its signed target,
architecture, payload size and digest before execution. The boot control
record must identify the confirmed slot and sequence, the optional
trial slot and sequence, and the remaining trial attempts.

Write and verify the inactive slot before publishing a trial record.
Persist the attempt decrement before transferring control to the trial
slot. Only a successful health acknowledgement may promote that slot
and advance the installed sequence. If attempts expire or verification
fails, select the previously confirmed slot. Recovery must remain
available if both slots or control records are invalid. A power loss
at any write boundary must leave at least one valid control record and
one previously confirmed bootable slot.

The implementation still needs redundant, checksummed control records,
durable ordering and readback, boot health acknowledgement, signed
kernel loading on both firmware paths, and interruption tests at each
transition. Protecting the rollback floor against deliberate disk
replay additionally requires a trusted monotonic store or equivalent
hardware-backed policy. Key rotation and revocation need their own
authenticated policy before production deployment.

## Verification

`make update-test` compares the native streaming verifier with packages
signed by the host cryptography library. It covers signature and digest
changes, wrong keys, rollback, malformed headers, and length errors.
`make update-qemu-test` boots BIOS and UEFI with an ephemeral test key,
checks valid and rejected packages, and exercises actual AFS staging.
It checks the single-file and chunked paths, the 393,216-byte staging
limit, oversize rejection, read-only capability denial, candidate bytes
after QEMU stops, and rejection of a corrupted chunk. Test keys are
created in a temporary directory and are never installed in the default
image.
