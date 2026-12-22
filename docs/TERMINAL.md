# AETHER Terminal

AETHER Terminal is a native AEX window client. Open it from the desktop icon,
the AETHER launcher, or F5. The serial shell also accepts `terminal` when the
compositor is running. The window supports the usual move, minimize, maximize
and close controls.

![AETHER Terminal running in QEMU](assets/aether-terminal-qemu.png)

## Using the shell

The prompt shows the current AFS directory. Commands operate on the mounted
volume. Relative paths are resolved from the prompt directory and absolute
paths begin with `/`.

| Command | Action |
| --- | --- |
| `help`, `version`, `pwd` | Show commands, the system name, or the current directory. |
| `cd [PATH]`, `ls [PATH]` | Change directory or list entries. A trailing slash identifies a directory. |
| `cat PATH` | Display file contents as text. Nonprintable bytes appear as question marks. |
| `mkdir PATH`, `rm PATH`, `mv OLD NEW` | Create a directory, delete an entry, or rename or move an entry. |
| `echo [TEXT]`, `clear` | Print arguments or clear the scrollback. |
| `run NAME [ARGS]` | Launch a root-level AEX and display its console output. |
| `exit` | Close the terminal. |

Quotes group arguments and a backslash escapes the next character. Use the
arrow keys to edit the line and recall history. Home and End move to the
line boundaries. Page Up and Page Down scroll the output. Ctrl+A and Ctrl+E
also move to the boundaries, Ctrl+L clears the screen, and Ctrl+C cancels
the current line or requests termination of a running child. Ctrl+D closes
an empty prompt.

For example, `run hello "hello from AETHER"` runs the included example
program and displays its argument. Programs launched by the terminal receive
no AFS or network rights. They can still use their normal nonprivileged
syscalls. The terminal itself receives AFS rights to support the file commands.

## Current limits

The shell has no pipes, redirection, environment variables, scripting, or
interactive child input. Child console writes are buffered in a 4096-byte
kernel queue. If a writer outruns the reader, the terminal reports truncated
output. Capture applies to the created task's console writes, and does not
automatically extend to its threads. The terminal keeps 128 logical output
lines and 32 history entries in memory for the current session.

## Implementation and checks

The client uses buffered compositor text and fill requests, then presents
the changed window content. Text requests are bounded and checked against
window ownership and dimensions. Syscalls 56 and 57 create an AEX with
captured console output and let its immediate parent drain the buffer before
reaping it. See the [syscall ABI](SYSCALL_ABI.md).

`make terminal-test` checks path resolution and argument parsing.
`make desktop-image-qemu-test` exercises the terminal shortcut, desktop icon,
launcher, directory creation, child execution and close controls in QEMU.
The desktop test also accepts `--system-disk` and `--bios` to exercise the
GPT image through UEFI and BIOS. Physical hardware remains untested.
