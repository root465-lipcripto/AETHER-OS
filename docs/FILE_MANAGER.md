# Files

Files browses the root directory of the mounted AFS volume. Open it from the
desktop with F1 or by clicking the Files icon. The desktop grants read-only
access to the application.

## Controls

Use J and K to select a file, then Enter to open its preview. A click selects
a row and a second click on the selected row opens it. Use N and P or the
buttons at the bottom of the preview to move between pages. Q closes the
window.

The preview reads up to 512 bytes at a time and formats seven rows per page.
ASCII text wraps at 38 columns and preserves line breaks. Tabs appear as one
space. The small desktop font displays letters in uppercase and unsupported
punctuation as question marks. Files with non-ASCII or control bytes in the
first read use a hexadecimal view. The header shows the starting byte offset
in hexadecimal. The last 128 page offsets are retained for backward
navigation.

Files remains read-only. Use the editor to create or modify a text file.
Directory creation, deletion and renaming are not available in this view.

## Verification

`make file-preview-test` checks text wrapping, line endings, binary
formatting and byte consumption. `make uefi-compositor-service-test`
opens a binary and a text file in QEMU, checks the displayed text pixels,
and verifies that paging forward and backward restores the same image.
