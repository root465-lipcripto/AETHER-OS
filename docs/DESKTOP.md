# Desktop settings and icons

Start `compositor` through `services.cfg`, then type `settings` at the AETHER
shell. The `settings` AEX program must be installed in the AFS root under that
exact name. The QEMU integration test builds and installs both programs.

To build them locally, run

```sh
./scripts/build-aex-c.sh userspace/compositor_service.c build/compositor.aex compositor
./scripts/build-aex-c.sh userspace/settings.c build/settings.aex settings
```

Add the resulting images to a disposable AFS volume with `tools/afs.py put`
under the names `compositor` and `settings`. The `services.cfg` file should
contain `compositor` followed by a newline.

## Controls

Press `1`, `2`, or `3` in the settings window to select Slate, Forest, or Amber.
Press `m` to toggle hover animation, `s` to save and apply, and `q` to close.
Settings are stored in the root file `desktop.cfg`. An absent or invalid file
uses Slate with motion enabled. Older files containing only a theme retain
motion by default.

![Settings window in OVMF/QEMU](assets/aether-settings-ovmf.png)

The desktop displays three simple placeholder illustrations for Files,
Settings, and Editor. Hovering highlights the icon and, when motion is
enabled, plays its four frames. The folder lifts, the gear turns and the
document highlights its lines. Leaving the icon restores its resting
image. With motion disabled, the highlight remains static. Windows cover icons
and prevent hover or clicks through them. A left click opens the corresponding
application. Files opens the read-only file manager, Settings opens desktop
settings, and Editor opens `notes.txt`. The editor can create that file when
saved. Use `edit FILE` in the shell to open a different file.

![Hovered folder on the Amber desktop](assets/aether-desktop-hover-ovmf.png)

The following preview is generated from the artwork. It shows each icon being
hovered in turn and is separate from the QEMU screenshot above.

![Preview of the three hover animations](assets/desktop-icons-hover.gif)

The screenshot is a QEMU framebuffer crop. The animation is rendered from
the same icon drawing code as the compositor, with the icons in their desktop
positions and enlarged for viewing.

## Implementation and permissions

`userspace/include/desktop_icons.h` contains the icon drawing and hit testing.
The compositor advances the hover frame using the kernel clock and repaints
the affected icon rectangle. Frames advance every 25 kernel timer ticks (nominally
250 ms). Only the hovered icon advances. The timing is defined in
`desktop_icons.h`.

The editable artwork lives in `assets/desktop`. Each text file contains four
24 by 20 pixel frames separated by an empty line. The first frame is the
resting image. A dot is transparent and the other characters select colors
from the palette in `tools/build-desktop-icons.py`. The generated
`userspace/include/desktop_icon_art.h` is checked into the repository so
building AETHER needs no artwork tools. After editing the frames, regenerate
it with

```sh
python3 tools/build-desktop-icons.py
make desktop-test
```

The artwork can be replaced without changing hover detection or application
launch behavior. To use your own artwork, add `files.png`, `settings.png` or
`editor.png` to that directory. An animated PNG or GIF with the same name is
also supported. Supply one image per icon, at exactly 24 by 20 pixels. The first
frame is the resting image. Additional frames play while the pointer is over
the icon. A single-frame image stays static. PNG transparency is blended with
the desktop background.

The compiler accepts up to 32 frames per icon. Frame durations are rounded to
the nearest 10 ms, with a minimum of 10 ms and a maximum of 10 seconds per
frame. Images without timing information use 250 ms. Remove an image override
to restore the corresponding text artwork. PNG/GIF imports require Pillow
when regenerating or checking the atlas. The generated header is sufficient
for ordinary system builds.

The optional preview generator requires Pillow and a host C compiler and runs with
`python3 tools/preview-desktop-icons.py`.

Init grants the compositor read access to `desktop.cfg` and grants the settings
task read/write access to that file only. The compositor accepts theme changes
from the settings task registered by init and checks that it owns the requesting
window. Ordinary window clients cannot change desktop settings through IPC.
The registration is tied to the task handle. The settings file is written before
the live apply request, so a failed apply can still take effect at next startup.
Opening a second settings window registers the newer task for live changes.
The current compositor uses a 640x400 surface, with the desktop occupying that
area of the GOP framebuffer.

The compositor sends a fixed application identifier to init on a left click.
Init validates the sender and selects the executable and permissions. Files
receives root-wide read access, Settings receives read/write access to
`desktop.cfg`, and Editor receives read/write access to `notes.txt`. Init reaps
exited children before a desktop launch. A click received while a shell line
is partly typed waits until that line is submitted. The compositor retains
one pending launch while the init mailbox is busy. The shell still has a limit
of four unreaped children, including the compositor.

## Verification

`make desktop-test` checks config parsing, encoding, icon bounds and frames.
`make desktop-image-qemu-test` builds the development volume and verifies that
each desktop icon opens and closes its application in OVMF/QEMU.
When Pillow is available it also compiles and checks sample PNG/GIF imports,
including transparency and unequal frame durations.
`make desktop-art-qemu-test` requires Pillow and checks an imported animated
PNG in OVMF/QEMU. It verifies the blended resting color, the hover frame and
restoration after the pointer leaves.
`make uefi-compositor-service-test` checks hover animation and restoration,
unauthorized theme-change denial, settings access, live changes, saved config,
and the theme and reduced-motion setting after reboot in OVMF/QEMU. It also
clicks all three icons, closes their windows, and checks that a partially typed
shell command survives a launch request.

The resting frame stays visible when the pointer leaves the icon. The native implementation uses the same general principle of allowing interaction-triggered motion to be disabled described in
[W3C Animation from Interactions](https://www.w3.org/WAI/WCAG22/Understanding/animation-from-interactions).
This is a native implementation and has no web media-query dependency.

## Motion reference

The [W3C guidance on animation from interactions](https://www.w3.org/WAI/WCAG21/Understanding/animation-from-interactions)
recommends allowing users to disable nonessential motion. The desktop motion
setting follows that principle. Hover feedback remains visible when animation
is disabled. This is a design reference for the native desktop.
