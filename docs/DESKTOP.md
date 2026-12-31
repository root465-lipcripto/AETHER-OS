# AETHER desktop

The desktop fills the GOP or VBE framebuffer using a 640×400 logical
surface. The default Slate theme displays the supplied iceberg and
sailboat image. Forest and Amber use solid backgrounds. The image is
center-cropped to the logical aspect ratio and indexed to 256 colors.

![Desktop with the iceberg wallpaper in QEMU](assets/aether-desktop-iceberg.png)

## Taskbar and launcher

The bottom bar contains the AETHER launcher, a button for each open
window and a UTC clock. Click AETHER to open the launcher, then select
Files, Settings, Editor, Web, Terminal or Arcade. Click a window button to bring that window
forward. Click the focused window’s button again to minimize it. Click a
minimized button to restore the window. The dash at the right of a window
title bar also minimizes it. The square maximizes the window to the
desktop work area. Click it again to restore the previous position and
size. The adjacent X sends a close request to the application. Click outside the launcher to dismiss it. The bar reserves
space below the window work area.

The launcher also accepts a case-insensitive search by typing part of an app
name. Use Up and Down to move through the filtered results, Enter to open the
selection, Backspace to edit the search, and Escape to close the menu. Mouse
selection and the F1 through F6 shortcuts remain available.

![Launcher open in QEMU](assets/aether-launcher.png)

![Launcher filtered to Terminal in QEMU](assets/aether-launcher-search.png)

![Files and Settings with taskbar buttons](assets/aether-taskbar-windows.png)

![Settings with AFS used and free block counts](assets/aether-settings-storage.png)

![A minimized window on the taskbar](assets/aether-taskbar-minimized.png)

![Files maximized within the work area](assets/aether-files-maximized.png)

Files opens the [file manager](FILE_MANAGER.md), Settings opens desktop
settings, and Editor opens `notes.txt`. Web opens [AETHER Web](BROWSER.md). Terminal opens [AETHER Terminal](TERMINAL.md). Games opens [AETHER Arcade](ARCADE.md). The F1 through F6 shortcuts
remain available in the same order. Applications can set a short window title. The
compositor checks window ownership before accepting a title change.
The editor asks for confirmation before discarding unsaved changes.
Press Q after the prompt to discard them, or save with the usual editor
commands. The application decides when to close its window.

Minimized windows retain their content and continue running. They do not
receive keyboard or pointer input. Focus moves to the topmost visible window
when a window is minimized. The bar supports four window slots, including
minimized windows. Title-bar controls appear on windows at least 32 pixels
wide for minimize, 48 pixels wide for close, and 64 pixels wide for
maximize. A maximized window fills the 638×352 client area, with its
title bar and border inside the 640×370 work area. The taskbar remains
visible. The application receives a resize event and redraws at the new
size. Files displays more rows, Editor expands its text viewport, and
AETHER Web reflows the document. The taskbar clock shows month, day, and time
in UTC (`MM-DD HH:MM`) from the kernel RTC. It displays dashes when the RTC
is unavailable.

## Icons and settings

The six original illustrations use a small shared palette and four
frames each. Only the hovered icon animates. The resting image returns
when the pointer leaves. A window covering an icon prevents activation
through that window.

In Settings, press 1, 2 or 3 to select Slate, Forest or Amber. Press
`m` to toggle motion, `r` to refresh the AFS storage snapshot, `s` to save
and apply, and `q` to close. The storage panel shows used and free 4 KiB
blocks; Settings receives a dedicated volume-space permission and cannot
list or read unrelated AFS files.
Settings are stored in `desktop.cfg`. An absent or invalid file uses
Slate with motion enabled. The existing theme names remain compatible
with saved configurations.

## Artwork and build

`assets/desktop/iceberg.png` is the 640×400 crop of the supplied image.
`iceberg.awp` contains the AWP2 header, 256 RGB palette entries and
one index per pixel. It is embedded in the compositor's initialized
data. The original 7680×4320 file is kept outside the repository.
The supplied image's redistribution rights have not been verified.

With Pillow installed, regenerate the indexed image and verify it with

```sh
python3 tools/build-wallpaper.py
python3 tools/build-wallpaper.py --check
```

To import another image, pass its path with `--source`. The importer applies
EXIF orientation and a centered Lanczos crop, then rebuilds the PNG and AWP2
files. Combine `--source` with `--check` to compare without writing.

The editable icon frames are in `assets/desktop/{files,settings,editor,web,terminal,games}.txt`.
Each frame has 24×20 palette symbols. Regenerate the drawings and C atlas
with

```sh
python3 tools/draw-desktop-icons.py
python3 tools/build-desktop-icons.py
```

The atlas compiler also accepts a `files.png`, `settings.png`,
`editor.png`, `web.png`, `terminal.png` or `games.png` override, including animated PNG/GIF frames at 24×20.
See `tools/desktop_icon_images.py` for timing and format limits.
Normal system builds use the checked-in assets and need no image tools.

## Verification

`make desktop-test` checks settings, icon behavior, taskbar hit testing,
and the native wallpaper decoder against every indexed pixel.
`make desktop-image-qemu-test` checks actual wallpaper pixels, icon
hover and launches, the launcher, taskbar switching, minimize and restore, maximize and restore,
title-bar close, and the editor’s unsaved-change confirmation in OVMF.
The system-disk test also runs through BIOS/VBE. The system-disk variant also exercises BIOS/VBE.
`make uefi-compositor-service-test` exercises window composition,
focus, input, application behavior and saved settings across reboot.
The test verifies framebuffer pixels directly and removes its temporary PPM
captures after success. Set `AETHER_USER_COMPOSITOR_CAPTURE` to a directory to
retain the main and restarted desktop frames as PPM files.
`make desktop-art-qemu-test` checks imported transparent animated art.
The system disk test scripts also support BIOS/VBE.

Set `AETHER_DESKTOP_CAPTURE=docs/assets` when running the desktop image
test to save the three QEMU screenshots. Fullscreen scaling stretches
the logical surface to the firmware resolution. Physical display
modes and hardware input remain unverified.

## Compositor redraw benchmark

`make compositor-benchmark` builds instrumented compositor variants in a
temporary directory. Two clients open overlapping 480×300 and 400×240 windows.
The foreground window moves horizontally, diagonally and across a larger
distance. Each scenario measures 12 redraws per boot. The default runs three
boots per policy in alternating order. Use
`python3 scripts/test-compositor-benchmark.py --runs 5` after `make uefi-build`
to collect more samples.

The measured interval starts inside the compositor's damage processing and
ends after the surface presentation syscall. The report includes the number of
pixels, the median serialized TSC delta and the number of repaint regions.
The client uses window move requests, which share the damage composition path
with mouse dragging. Input delivery latency is outside this measurement.
Instrumentation is disabled in the normal compositor build.

One run on QEMU/OVMF with the emulated EPYC-v4 profile produced these results.
Each median combines 36 redraws per scenario and policy.

| Extra bounding area | Movement | Pixels per boot | Median TSC ticks | Regions per boot |
| --- | --- | ---: | ---: | ---: |
| 0% | Horizontal | 1,281,228 | 116,261,166 | 12 |
| 5% | Horizontal | 1,281,228 | 119,307,202 | 12 |
| 15% | Horizontal | 1,281,228 | 117,691,980 | 12 |
| 0% | Diagonal | 1,353,724 | 121,193,478 | 12 |
| 5% | Diagonal | 1,353,724 | 124,409,306 | 12 |
| 15% | Diagonal | 1,353,724 | 123,622,646 | 12 |
| 0% | Jump | 2,483,124 | 185,245,816 | 23 |
| 5% | Jump | 2,572,048 | 175,203,812 | 12 |
| 15% | Jump | 2,572,048 | 177,840,194 | 12 |

The larger thresholds reduced region count for jumps at the cost of more
pixels. Horizontal and diagonal scenarios used identical regions across
policies. The production threshold remains 0% because the observed timing
differences are limited to an emulated workload and do not establish a
general improvement. TSC deltas include scheduling and syscall time and
cannot be treated as physical AMD measurements.

## Window resizing

Maximization keeps the original geometry and pixel allocation while a
separate bounded surface is active. Restoration copies the original
client rectangle back and releases the maximized surface. Allocation
failure leaves the window unchanged. Moving and resizing a maximized
window through client requests returns EBUSY.

The compositor sends resize events after a title-bar toggle or a completed
grip drag. The client helper acknowledges a resize when the event is
consumed. After a maximized window is restored, drawing requests from the
old viewport are clipped to the current buffer until the matching
acknowledgement arrives. Clients using the wire protocol directly should
send AETHER_WINDOW_ACK_RESIZE with the event's width and height.

The terminal includes a `reboot` command. It requests the kernel reset through
a system-control right delegated by the boot `init` process. Firmware reset
registers are currently supported only for the ACPI 8-bit System I/O form; the
kernel falls back to the legacy 8042 reset request when that register is not
available. `poweroff` requests ACPI S5 through the same capability. The current
implementation extracts the static `\_S5` package and supports the legacy
16-bit PM1 System I/O control register. It also supports the HW-reduced
8-bit Sleep Control register when it is in System I/O space. It does not
interpret AML methods such as `_PTS`, and HW-reduced System Memory or PCI
Configuration Space registers remain unsupported.
