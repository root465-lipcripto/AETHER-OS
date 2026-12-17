# Files

Files browses the mounted AFS volume. Open it from the
desktop with F1 or by clicking the Files icon. The desktop grants read and
rename and delete access to the application.

## Controls

Use J and K to select an entry, then Enter to open a directory or a file
preview. Directory names end with a slash. Backspace returns to the parent.
A click selects a row and a second click on the selected row opens it. Use N and P or the
buttons at the bottom of the preview to move between pages. Q closes the
window.

Press R on a selected file to edit its name. Backspace removes the last
character. The keyboard accepts printable ASCII for new characters. Press Enter
to save or Escape to cancel. The buttons at the bottom
of the dialog also save or cancel. Existing names are rejected and the
dialog remains open so the name can be corrected.

Press D on a selected file to open the deletion confirmation. Enter confirms
and Escape cancels. The buttons at the bottom support the same actions.
Deletion releases the file's blocks for reuse and cannot be undone in Files.

The preview reads up to 512 bytes at a time and formats seven rows per page.
ASCII text wraps at 38 columns and preserves line breaks. Tabs appear as one
space. The small desktop font displays letters in uppercase and unsupported
punctuation as question marks. Files with non-ASCII or control bytes in the
first read use a hexadecimal view. The header shows the starting byte offset
in hexadecimal. The last 128 page offsets are retained for backward
navigation.

Files cannot write file contents. The editor currently accepts root-level
filenames. Create directories with `mkdir PATH` in the shell. Files can
rename entries within their current directory and delete files or empty
directories.
Launching Files through `start-read` grants read-only access, so renaming
through that path returns a permission error.
AFS currently has no protected system filenames. Renaming or deleting a boot
or service image can prevent the next startup from loading it.

## Verification

`make file-preview-test` checks text wrapping, line endings, binary
formatting and byte consumption. `make uefi-compositor-service-test`
opens a binary and a text file in QEMU, checks the displayed text pixels,
and verifies that paging forward and backward restores the same image.
`make files-rename-qemu-test` opens Files from the desktop, checks collision
handling and cancellation, renames a disposable file, opens its preview,
and checks deletion confirmation and cancellation. It also navigates nested
directories and renames and deletes a nested file. The host verifies the
resulting volume. The test uses UEFI/QEMU.
