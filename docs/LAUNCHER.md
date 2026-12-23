# Development launcher

Run the desktop in a QEMU GTK window from any directory after enabling the Bash alias.

```bash
source /path/to/aether-os/scripts/aether-env.sh
aether
```

The script rebuilds the kernel, UEFI boot image, desktop applications and default
AFS volume on every launch. Close the QEMU window before starting the next
build. The next launch picks up source and asset changes automatically. An
already running guest does not hot-reload source changes.

The default guest uses UEFI, one emulated AMD EPYC v4 CPU, 512 MiB of RAM,
VirtIO storage and a VirtIO network adapter with QEMU user networking. The
launcher uses software emulation by default. The network adapter requires a
QEMU build with user networking support. The browser's current IPv6 and DNS
requirements still apply.

## Options

```bash
aether --no-build           # boot the last successful build
aether --bios               # use the BIOS boot path
aether --accel kvm          # use KVM when available to the current user
aether --offline            # omit the network adapter
aether --serial             # route COM1 to the current terminal
aether --headless --serial  # run without a window
aether --fresh              # start a clean guest volume, retaining the old one
aether --help
```

Use `--cpu` and `--memory` to override the default virtual hardware. Set
`AETHER_QEMU`, `AETHER_OVMF_CODE`, and `AETHER_OVMF_VARS` to select an
emulator and matching firmware pair. Set `AETHER_STATE_DIR` or pass
`--state-dir` to keep a separate development environment. `AETHER_ACCEL`,
`AETHER_CPU`, and `AETHER_MEMORY` provide defaults for the corresponding
options.

## Requirements

The build needs Bash, GCC, GNU binutils, Python 3, core utilities, `mkfs.fat`
and mtools (`mmd` and `mcopy`). A graphical launch needs QEMU's GTK display
backend and access to the desktop session. UEFI needs matching OVMF code and
variable-store images. The launcher discovers common Linux firmware paths and
`qemu-system-x86_64` on PATH. It also checks
`$HOME/Datos/Applications/qemu-fedora45` for a local Fedora installation.
Set `AETHER_QEMU_HOME` to use a different local installation with the same
directory structure. Other machines can supply their own paths using the
variables above. No system packages are installed by the launcher.

## State and recovery

The default state directory is `.aether-state/` in the repository. It is
ignored by Git. The launcher holds an exclusive lock while building or
running QEMU. A successful build is published through the `build` symlink.
A failed build leaves the previous successful build available.

Each AFS generation contains the original build in `baseline.afs` and the
writable guest disk in `desktop.afs`. When the default volume changes, the
launcher carries forward guest file additions, edits and deletions. Built-in
programs are always taken from the new build. The previous generation remains
in `generations/` for recovery. Changes to other files made in the guest take
precedence over changed defaults. The `CURRENT` file selects the active
generation. OVMF variables are also retained locally.

The host validates AFS before merging. If a guest stopped with a pending
journal, use `aether --no-build` to boot the existing volume and allow AETHER
to recover it, then close QEMU normally and launch again. If validation still
fails, preserve the affected generation for inspection. `aether --fresh`
creates a clean generation while retaining the old disk. The launcher does not
automatically prune old guest generations. Build output and serial diagnostics
are in `build.log` and `serial.log`. Serial output goes to the terminal when
`--serial` is selected.
