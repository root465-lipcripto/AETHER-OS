# AETHER text editor

The editor is a ring-3 AEX client of the compositor and AFS. Install the
`editor` AEX image in the AFS root and start the compositor through
`services.cfg`. At the shell, use `edit PATH` to open or create a file in an
existing directory. The shell accepts paths without spaces up to 123 bytes.
It delegates read and write access to that exact path to the editor task.
The editor receives the compositor handle and path through IPC.

Build the executable with

```sh
./scripts/build-aex-c.sh userspace/text_editor.c build/editor.aex editor userspace/editor_buffer.c
```

Add `build/editor.aex` to a disposable AFS image under the name `editor` using
`tools/afs.py put`. Include `compositor` in `services.cfg` and install the
compositor executable as described in [Services](SERVICES.md). The QEMU
integration test constructs this image automatically.

![AETHER editor displaying sample.txt in OVMF/QEMU](assets/aether-editor-ovmf-crop.png)

The image is a crop of the QEMU framebuffer, enlarged three times using
nearest-neighbor scaling.

## Controls

Type printable ASCII and use Enter or Backspace to edit. Tab switches between
insertion and command mode. In command mode, `h`, `j`, `k`, and `l` move left,
down, up, and right. `x` deletes the character at the cursor, `s` saves, and
`q` closes the window. Unsaved changes require a second `q` to discard them.
Tab returns to insertion mode. The footer shows the available commands and
save status. Existing tab bytes are retained and displayed as single cells.

The buffer holds up to 4,096 normalized bytes. Input must be printable ASCII,
tabs, and consistent LF or CRLF line endings. CRLF files retain their line
endings when saved. Mixed endings, binary data, and larger files are rejected.
The visible area scrolls to keep the cursor in view. Undo, Unicode, selection,
and recovery after a failed save are currently unsupported. A save writes
the complete file through AFS.

## Verification

`make editor-test` covers encoding, bounds, navigation, insertion and deletion.
`make uefi-compositor-service-test` boots under OVMF/QEMU, launches the editor
through the shell, sends keyboard input, saves, closes the window, and reads
the modified file through AFS. It also checks a nested path longer than
64 bytes. Physical hardware has not been tested.
