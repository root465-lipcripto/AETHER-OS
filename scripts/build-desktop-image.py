#!/usr/bin/env python3
"""Build an AFS development volume containing the desktop and browser."""
import argparse
import os
from pathlib import Path
import subprocess
import sys
import tempfile

ROOT = Path(__file__).resolve().parents[1]
sys.path.insert(0, str(ROOT / "tools"))
import afs


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--output", type=Path, default=ROOT / "build/AETHER-desktop.afs")
    parser.add_argument("--web-root", type=Path, default=ROOT / "assets/web",
                        help="directory containing index.html and about.html")
    parser.add_argument("--iid-key", type=Path,
                        help="optional 32-byte deterministic key for isolated tests")
    parser.add_argument("--replace", action="store_true", help="replace an existing regular output file")
    args = parser.parse_args()
    output = args.output.absolute()
    output.parent.mkdir(parents=True, exist_ok=True)
    if output.is_symlink() or (output.exists() and (not args.replace or not output.is_file())):
        parser.error("output exists or is a symlink; choose a new path or use --replace for a regular file")

    with tempfile.TemporaryDirectory(dir=output.parent, prefix=".desktop-") as directory:
        work = Path(directory)

        def run(*command):
            subprocess.run(command, check=True, stdout=subprocess.DEVNULL)

        run("as", "--64", "-o", work / "init.o", ROOT / "examples/init.S")
        for section in ("text", "data"):
            run("objcopy", "-O", "binary", f"--only-section=.{section}", work / "init.o", work / section)
        run(sys.executable, ROOT / "tools/aex.py", "pack", work / "init.aex",
            "--code", work / "text", "--data", work / "data", "--bss-size", "0", "--stack-pages", "2")
        run(ROOT / "scripts/build-aex-c.sh", ROOT / "userspace/compositor_service.c",
            work / "compositor.aex", "compositor")
        for source, name, libraries in (
            ("settings.c", "settings", ()),
            ("terminal.c", "terminal", ("terminal_pipeline.c", "terminal_job.c")),
            ("hello.c", "hello", ()),
            ("readline.c", "readline", ()),
            ("stream.c", "stream", ()),
            ("../tests/task_capabilities_denied.c", "task-capabilities-denied", ()),
            ("arcade.c", "games", ("arcade_core.c",)),
            ("file_manager_client.c", "file-manager.aex", ()),
            ("text_editor.c", "editor", ("editor_buffer.c",)),
        ):
            run(ROOT / "scripts/build-aex-c.sh", ROOT / "userspace" / source,
                work / (name + ".aex"), name,
                *(ROOT / "userspace" / library for library in libraries))
        run(ROOT / "scripts/build-browser.sh", work / "browser.aex")
        run(ROOT / "scripts/build-network-service.sh", work / "network.aex")
        run(ROOT / "scripts/build-aex-c.sh", ROOT / "userspace/service_supervisor.c",
            work / "supervisor.aex", "supervisor", ROOT / "userspace/service_config.c")
        (work / "services.cfg").write_text("compositor\nsupervisor\n")
        # Network clients start their own scoped worker on demand. Starting a
        # second supervised consumer would race for the shared NIC RX queue.
        (work / "supervisor.cfg").write_text("")
        iid_key = args.iid_key.read_bytes() if args.iid_key else bytes(32)
        if len(iid_key) != 32:
            parser.error("--iid-key must contain exactly 32 bytes")
        (work / "ipv6-iid.key").write_bytes(iid_key)
        image = work / "desktop.afs"
        afs.format_image(image, 8 * 1024 * 1024)
        for name in ("init.aex", "services.cfg", "supervisor.aex", "supervisor.cfg", "ipv6-iid.key"):
            afs.put_file(image, name, work / name)
        for name in ("compositor", "supervisor", "browser", "network", "settings", "file-manager.aex", "editor", "terminal", "hello", "readline", "stream", "task-capabilities-denied", "games"):
            afs.put_file(image, name, work / (name + ".aex"))
        for name in ("index.html", "about.html"):
            afs.put_file(image, name, args.web_root / name)
        afs.put_file(image, "terminal-demo.aesh", ROOT / "examples/terminal-demo.aesh")
        if args.replace:
            os.replace(image, output)
        else:
            os.link(image, output)
    print(f"Desktop AFS image: {output}")


if __name__ == "__main__":
    main()
