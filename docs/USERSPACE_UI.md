# AEX window UI helpers

`userspace/include/window_client.h` is the synchronous C client for the optional
ring-3 compositor service. A client consumes the 8-byte compositor handle sent
by `init`, opens a content window, sends drawing requests, and blocks while
waiting for input events. The helper buffers input events that arrive while a
request is awaiting its reply.

## Minimal client flow

```c
#include "include/window_client.h"

struct aether_window_client client;
struct aether_window_reply reply;
uint32_t window;

if (!aether_window_client_connect(&client)) return 1;
if (!aether_window_client_open(&client, 24, 32, 300, 180,
                               &window, &reply)) return 1;
if (!aether_window_client_fill(&client, window, 0, 0, 300, 180,
                               0xff182333, &reply)) return 1;
```

The open position describes the outer frame; its width and height describe the
content area. Fill coordinates are local to that content area. Every operation
returns `false` for a transport or protocol failure; a valid reply may still
carry a nonzero `reply.status` when the service rejects a request. Clients
should close their window before exiting. The service also reclaims windows
after an abrupt client exit.

## Basic text

`userspace/include/window_ui.h` builds on the fill helper and provides
`aether_window_ui_text(client, window, x, y, text, color, scale, reply)`. It
draws a compact 3-by-5 uppercase bitmap alphabet, digits, and a small set of
punctuation using horizontal fill runs. Lowercase ASCII letters are displayed
as uppercase. Scale is limited to 1 through 4; unsupported characters render
as blank cells. The helper is intentionally small and synchronous, so long text
can require many IPC round trips. It has no font shaping, Unicode, clipping
policy, widgets, or asynchronous event loop.

## File manager example

`userspace/file_manager_client.c` demonstrates the two headers. It lists the
AFS root, displays entries in a window, changes selection with `j` and `k`, and
reads the selected file's first 256 bytes when Enter is pressed. The current
example confirms the result through its serial status line rather than showing
file contents in the window. Start it with
`start-read file-manager.aex`; that shell command grants the global AFS read
right so the program can list and read files. AFS writes remain denied. The
window service itself is still an optional UEFI GOP prototype, not a complete
desktop environment.

Run `make uefi-compositor-service-test` to build and exercise the service and
example under OVMF/QEMU. This test verifies permission denial for ordinary
`start`, read-only access for `start-read`, file-list display, keyboard
selection, file reads, and window closure. It does not prove operation on
physical AMD hardware.

## Text editor

The [text editor](EDITOR.md) uses the same window client protocol and receives
read/write access to a single AFS filename from `init`. It supports keyboard
editing, scrolling, saving and discard confirmation.

## Buffered drawing and large windows

The compositor accepts windows up to 480 by 300 client pixels. A window opened
within the original 120 by 120 limit retains that smaller resize capacity.
Larger windows allocate guarded user memory and release it when closed or when
the client exits.

`aether_window_client_buffer_fill` and `aether_window_client_bitmap` update
the window's backing pixels without immediately requesting a repaint. Bitmap
messages contain up to 16 by 16 one-bit pixels and a foreground color.
`aether_window_client_present` requests a repaint of the window. Other
compositor repaints can expose buffered changes before presentation.

Mouse events retain screen coordinates in `x` and `y`. The low and high
16 bits of `code` contain signed client-local X and Y coordinates. A resize
event reports client width and height in the same halves of `code` when
the user releases the resize grip. Clients can use these events to relayout
after moving or resizing a window.

## Window titles

After opening a window, call
`aether_window_client_title(client, window, title, reply)` to set a
printable ASCII title of up to 12 characters. The service checks ownership
of the window. Titles appear in the title bar and taskbar.

## Buffered text

`aether_window_client_text` draws up to 32 printable ASCII characters
into the owned window buffer. The scale is 1 or 2, with a cell size of
four by five scaled pixels. The foreground is transparent outside the
glyphs. Clear the background with `aether_window_client_buffer_fill` and
call `aether_window_client_present` after drawing. The terminal uses this
interface to update changed rows without repainting the full desktop.
