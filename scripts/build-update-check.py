#!/usr/bin/env python3
"""Build a read-only AEX update verifier with a provisioned public key."""
import argparse
from pathlib import Path
import shutil
import subprocess
import sys
import tempfile

ROOT = Path(__file__).resolve().parents[1]
sys.path.insert(0, str(ROOT / "tools"))
from update_package import public_key


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--public-key", type=Path, required=True)
    parser.add_argument("--installed-sequence", type=int, required=True)
    parser.add_argument("--output", type=Path, required=True, help="new AEX file")
    mode = parser.add_mutually_exclusive_group()
    mode.add_argument("--stage", action="store_true", help="build the candidate-only staging variant")
    mode.add_argument("--candidate", action="store_true", help="verify the staged candidate")
    args = parser.parse_args()
    if not 0 <= args.installed_sequence < 1 << 64:
        parser.error("installed sequence must fit an unsigned 64-bit integer")
    try:
        modulus = public_key(args.public_key).public_numbers().n.to_bytes(256, "big")
        (ROOT / "build").mkdir(exist_ok=True)
        with tempfile.TemporaryDirectory(dir=ROOT / "build", prefix="update-check-") as directory:
            work = Path(directory)
            wrapper = work / "wrapper.c"
            wrapper.write_text(("#define AETHER_UPDATE_STAGE 1\n" if args.stage else
                                "#define AETHER_UPDATE_CANDIDATE 1\n" if args.candidate else "") +
                "#define AETHER_UPDATE_KEY_BYTES {" +
                ",".join(f"0x{x:02x}" for x in modulus) + "}\n" +
                f"#define AETHER_UPDATE_INSTALLED_SEQUENCE UINT64_C({args.installed_sequence})\n" +
                f'#include "{ROOT / "userspace/update_check.c"}"\n')
            output = work / "update-check.aex"
            subprocess.run([ROOT / "scripts/build-aex-c.sh", wrapper, output, "update-check",
                ROOT / "userspace/update_manifest.c", ROOT / "userspace/sha256.c",
                ROOT / "userspace/rsa_verify.c"], check=True, stdout=subprocess.DEVNULL)
            with args.output.open("xb") as destination, output.open("rb") as source:
                shutil.copyfileobj(source, destination)
        print(f"Built {args.output}")
    except (ValueError, OSError, subprocess.CalledProcessError) as exc:
        parser.exit(1, f"update checker: {exc}\n")


if __name__ == "__main__":
    main()
